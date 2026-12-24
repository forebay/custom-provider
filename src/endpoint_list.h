#ifndef CUSTOM_PROVIDER_ENDPOINT_LIST_H
#define CUSTOM_PROVIDER_ENDPOINT_LIST_H

#include <stddef.h>
#include <stdint.h>

#include "effort.h"
#include "runtime/http.h"
#include "spisor/status.h"
#include "spisor/value.h"
#include "wire_format.h"

#define ENDPOINT_DIALECT_OLDER "older"

/** The most tokens a size may name, past what any model takes, so a number with digits too many is told. */
#define ENDPOINT_MOST_TOKENS 100000000

/** What a model takes and writes at most, in tokens, each 0 when the setting names none. */
typedef struct endpoint_sizes {
    uint64_t context;
    uint64_t output;
    /** The first member whose value is no size, static text, NULL when there is none. */
    const char *wrong_member;
} endpoint_sizes;

/** What the setting says of whether a model takes `temperature` and `top_p` though it may think. */
typedef struct sampling_word {
    int is_taken;
    int is_stated;
    /** 1 for a value that is neither true nor false. */
    int is_wrong;
} sampling_word;

/** A model the endpoint lists, its `id` NULL when it has no such text. */
typedef struct endpoint_model {
    const char *id;
    /** Its own, and the endpoint's where it names none. */
    endpoint_sizes sizes;
    /** Its own, and the endpoint's where it has no list. */
    effort_list efforts;
    /** Its own, and the endpoint's where it says nothing. */
    sampling_word sampling;
    /** The first member a model has none of, NULL when there is none. */
    const char *unknown_member;
} endpoint_model;

/**
 * One item of the `endpoints` setting. `id`, `label` and `base_url` are NULL when the item has no such text. An
 * endpoint with a `problem` is configured and never served.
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
    /** The entry of services.json it was added from, NULL for one the user wrote. */
    const char *service;
    /** What its requests carry beside the format's own headers, as named_headers.h reads it; NULL for nothing. */
    const spisor_value *headers;
    /** What counts for each model that names none of its own. */
    endpoint_sizes sizes;
    /** What counts for each model that has no list of its own, an empty one as none. */
    effort_list efforts;
    sampling_word sampling;
    /** The first member an endpoint has none of, NULL when there is none. */
    const char *unknown_member;
    endpoint_model *models;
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
