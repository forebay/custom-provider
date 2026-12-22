#include "endpoint_origin.h"

#include <string.h>

#include "spisor/allocation.h"
#include "text.h"

/** Cuts the port the scheme has anyway off the origin, so a url naming it and one that does not are of one origin. */
static void drop_default_port(char *origin) {
    const char *port = text_starts_with(origin, "https:") ? ":443" : ":80";
    size_t length = strlen(origin);
    size_t port_length = strlen(port);
    if (length > port_length && strcmp(origin + length - port_length, port) == 0) {
        origin[length - port_length] = '\0';
    }
}

int endpoint_origin(const char *base_url, char **origin) {
    *origin = NULL;
    const char *scheme_end = base_url == NULL ? NULL : strstr(base_url, "://");
    if (scheme_end == NULL) {
        return 1;
    }
    const char *host = scheme_end + 3;
    size_t host_length = strcspn(host, "/?#");
    if (host_length == 0) {
        return 1;
    }
    char *copy = spisor_memory_duplicate_text(base_url);
    if (copy == NULL) {
        return 0;
    }
    copy[(size_t)(host - base_url) + host_length] = '\0';
    text_make_lower_case(copy);
    drop_default_port(copy);
    *origin = copy;
    return 1;
}
