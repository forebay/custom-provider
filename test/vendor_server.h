#ifndef CUSTOM_CONNECTOR_TEST_VENDOR_SERVER_H
#define CUSTOM_CONNECTOR_TEST_VENDOR_SERVER_H

/**
 * @file
 * A loopback HTTP/1.1 server standing in for a vendor: it reads each request whole, its body too, before it answers,
 * and records it, so a test sees what the vendor was asked.
 */

#include <stddef.h>

/** How a request to `path` is answered: a status, whole extra header lines, a body, and whether it then stays open. */
typedef struct vendor_route {
    const char *path;
    int status;
    const char *header_lines;
    const char *body;
    /** 1 to send no length and leave the answer open after the body until the client closes it. */
    int held_open;
} vendor_route;

typedef struct vendor_server vendor_server;

/** Starts serving `count` routes on a port of the system's choice; NULL when it cannot. */
vendor_server *vendor_server_start(const vendor_route *routes, size_t count);

unsigned short vendor_server_port(const vendor_server *server);

/** Every request received so far, heads and bodies in order, copied into `log`. */
void vendor_server_read_log(vendor_server *server, char *log, size_t capacity);

/** How many answers held open the client closed. */
unsigned vendor_server_closed(vendor_server *server);

void vendor_server_stop(vendor_server *server);

#endif
