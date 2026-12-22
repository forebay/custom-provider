#ifndef CUSTOM_PROVIDER_ENDPOINT_LIST_H
#define CUSTOM_PROVIDER_ENDPOINT_LIST_H

#include <stddef.h>

#include "runtime/http.h"
#include "spisor/status.h"
#include "spisor/value.h"
#include "wire_format.h"

#define ENDPOINT_DIALECT_OLDER "older"

/**
 * One item of the `endpoints` setting. `id`, `label` and `base_url` are NULL when the item has no such text, and
 * `models` holds NULL for one that is no text. An endpoint with a `problem` is configured and never served.
 */
typedef struct endpoint {
    const char *id;
    const char *label;
    const char *base_url;
    const char *format_name;
    /** The wire format it speaks, NULL when `format_name` names none. */
    const wire_format *format;
    /** NULL or empty for the format as its vendor has it now, ENDPOINT_DIALECT_OLDER for a server that lags behind. */
    const char *dialect;
    const char **models;
    size_t model_count;
    /** What `http` tells the user of a base url whose requests others in the network can read, its own; else NULL. */
    const char *clear_note;
    char *problem;
} endpoint;

/** The endpoints in the order they are configured, their texts held by the setting's own tree. */
typedef struct endpoint_list {
    endpoint *items;
    size_t count;
    spisor_value_tree setting;
} endpoint_list;

/**
 * Reads the setting's value into `list`, freed with endpoint_list_release, each endpoint checked by endpoint_rules.
 *
 * @param setting the value read, moved into the list whatever is answered.
 * @return OK; REFUSED for a value that is no list or a `http` that cannot tell what travels in clear; OUT_OF_MEMORY;
 * `list` empty unless OK.
 */
spisor_status endpoint_list_read(const runtime_http *http, spisor_value_tree *setting, endpoint_list *list,
                                 spisor_refusal *refusal);

void endpoint_list_release(endpoint_list *list);

#endif
