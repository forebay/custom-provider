#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#endif

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET server_socket;
#define NO_SOCKET INVALID_SOCKET
#define close_socket closesocket
#define SEND_FLAGS 0
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int server_socket;
#define NO_SOCKET (-1)
#define close_socket close
#if defined(MSG_NOSIGNAL)
#define SEND_FLAGS MSG_NOSIGNAL
#else
#define SEND_FLAGS 0
#endif
#endif

#include "vendor_server.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "spisor/mutex.h"
#include "threads.h"

#define REQUEST_BYTES 16384
#define LOG_BYTES 65536
#define STOP_PATH "/stop"
/** 127.0.0.1, written out since macOS hides INADDR_LOOPBACK under _POSIX_C_SOURCE. */
#define LOOPBACK_ADDRESS 0x7f000001

struct vendor_server {
    server_socket listener;
    unsigned short port;
    const vendor_route *routes;
    size_t route_count;
    spisor_mutex lock;
    char log[LOG_BYTES];
    test_thread thread;
    unsigned closed;
};

static void send_text(server_socket connection, const char *text) {
    size_t length = strlen(text);
    while (length > 0) {
        int sent = (int)send(connection, text, (int)length, SEND_FLAGS);
        if (sent <= 0) {
            return;
        }
        text += sent;
        length -= (size_t)sent;
    }
}

static size_t declared_length(const char *head) {
    static const char *const NAMES[] = {"\r\nContent-Length:", "\r\ncontent-length:"};
    const char *found = NULL;
    for (size_t index = 0; index < 2 && found == NULL; index++) {
        found = strstr(head, NAMES[index]);
    }
    return found == NULL ? 0 : (size_t)strtoul(strchr(found, ':') + 1, NULL, 10);
}

static int is_whole(const char *request, size_t length) {
    const char *end = strstr(request, "\r\n\r\n");
    return end != NULL && length >= (size_t)(end + 4 - request) + declared_length(request);
}

static void read_request(server_socket connection, char *request) {
    size_t length = 0;
    int received = 1;
    request[0] = '\0';
    while (received > 0 && length + 1 < REQUEST_BYTES && !is_whole(request, length)) {
        received = (int)recv(connection, request + length, (int)(REQUEST_BYTES - 1 - length), 0);
        length += received > 0 ? (size_t)received : 0;
        request[length] = '\0';
    }
}

static void record(vendor_server *server, const char *request) {
    spisor_mutex_lock(&server->lock);
    size_t used = strlen(server->log);
    snprintf(server->log + used, sizeof server->log - used, "%s\n", request);
    spisor_mutex_unlock(&server->lock);
}

static int is_for(const char *request, const char *path) {
    const char *asked = strchr(request, ' ');
    size_t length = strlen(path);
    return asked != NULL && strncmp(asked + 1, path, length) == 0 && asked[1 + length] == ' ';
}

static void wait_until_closed(server_socket connection) {
    char ignored[64];
    while (recv(connection, ignored, sizeof ignored, 0) > 0) {
    }
}

static void answer(vendor_server *server, server_socket connection, const vendor_route *route) {
    char head[512];
    char length_line[64] = "";
    if (!route->held_open) {
        snprintf(length_line, sizeof length_line, "Content-Length: %u\r\n", (unsigned)strlen(route->body));
    }
    snprintf(head, sizeof head, "HTTP/1.1 %d Vendor\r\nConnection: close\r\n%s%s\r\n", route->status,
             route->header_lines == NULL ? "" : route->header_lines, length_line);
    send_text(connection, head);
    send_text(connection, route->body);
    if (route->held_open) {
        wait_until_closed(connection);
        spisor_mutex_lock(&server->lock);
        server->closed++;
        spisor_mutex_unlock(&server->lock);
    }
}

static void answer_request(vendor_server *server, server_socket connection, const char *request) {
    static const vendor_route UNKNOWN = {"", 404, NULL, "no such path", 0};
    const vendor_route *route = &UNKNOWN;
    for (size_t index = 0; index < server->route_count && route == &UNKNOWN; index++) {
        if (is_for(request, server->routes[index].path)) {
            route = &server->routes[index];
        }
    }
    answer(server, connection, route);
}

static void serve(void *data) {
    vendor_server *server = data;
    char *request = malloc(REQUEST_BYTES);
    for (int stopped = request == NULL; !stopped;) {
        server_socket connection = accept(server->listener, NULL, NULL);
        if (connection == NO_SOCKET) {
            break;
        }
        read_request(connection, request);
        stopped = is_for(request, STOP_PATH);
        if (!stopped) {
            record(server, request);
            answer_request(server, connection, request);
        }
        close_socket(connection);
    }
    free(request);
}

static struct sockaddr_in loopback_address(unsigned short port) {
    struct sockaddr_in address;
    memset(&address, 0, sizeof address);
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(LOOPBACK_ADDRESS);
    address.sin_port = htons(port);
    return address;
}

/** Listens on a free loopback port; 0 when it cannot. */
static int listen_on_loopback(vendor_server *server) {
    struct sockaddr_in address = loopback_address(0);
#if defined(_WIN32)
    int size = (int)sizeof address;
#else
    socklen_t size = sizeof address;
#endif
    server->listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (server->listener == NO_SOCKET || bind(server->listener, (struct sockaddr *)&address, sizeof address) != 0 ||
        listen(server->listener, 8) != 0 || getsockname(server->listener, (struct sockaddr *)&address, &size) != 0) {
        return 0;
    }
    server->port = ntohs(address.sin_port);
    return 1;
}

vendor_server *vendor_server_start(const vendor_route *routes, size_t count) {
#if defined(_WIN32)
    WSADATA started;
    if (WSAStartup(MAKEWORD(2, 2), &started) != 0) {
        return NULL;
    }
#endif
    vendor_server *server = calloc(1, sizeof *server);
    spisor_mutex unheld = SPISOR_MUTEX_INIT;
    if (server == NULL) {
        return NULL;
    }
    server->lock = unheld;
    server->routes = routes;
    server->route_count = count;
    if (!listen_on_loopback(server) || !start_test_thread(&server->thread, serve, server)) {
        free(server);
        return NULL;
    }
    return server;
}

unsigned short vendor_server_port(const vendor_server *server) {
    return server->port;
}

void vendor_server_read_log(vendor_server *server, char *log, size_t capacity) {
    spisor_mutex_lock(&server->lock);
    snprintf(log, capacity, "%s", server->log);
    spisor_mutex_unlock(&server->lock);
}

unsigned vendor_server_closed(vendor_server *server) {
    spisor_mutex_lock(&server->lock);
    unsigned closed = server->closed;
    spisor_mutex_unlock(&server->lock);
    return closed;
}

/** @implNote Asks the server to stop over a connection of its own, which wakes an accept on every platform. */
void vendor_server_stop(vendor_server *server) {
    struct sockaddr_in address = loopback_address(server->port);
    server_socket connection = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (connection != NO_SOCKET && connect(connection, (struct sockaddr *)&address, sizeof address) == 0) {
        send_text(connection, "GET " STOP_PATH " HTTP/1.1\r\n\r\n");
    }
    join_test_thread(&server->thread);
    close_socket(connection);
    close_socket(server->listener);
    free(server);
}
