#ifndef CUSTOM_CONNECTOR_PROVIDER_LIST_H
#define CUSTOM_CONNECTOR_PROVIDER_LIST_H

#include <stddef.h>
#include <stdint.h>

#include "effort.h"
#include "provider_sizes.h"
#include "runtime/http.h"
#include "service_list.h"
#include "spisor/status.h"
#include "spisor/value.h"
#include "wire_format.h"

#define PROVIDER_DIALECT_OLDER "older"

/** What the setting says of whether a model takes `temperature` and `top_p` though it may think. */
typedef struct sampling_word {
    int is_taken;
    int is_stated;
    /** 1 for a value that is neither true nor false. */
    int is_wrong;
} sampling_word;

/** A model the provider lists, its `id` NULL when it has no such text. */
typedef struct provider_model {
    const char *id;
    /** Its own, the provider's where it names none, and what its service's entry says where neither does. */
    provider_sizes sizes;
    /** Its own, the provider's where it has no list, and its service's where neither does. */
    effort_list efforts;
    /** Its own, and the provider's where it says nothing. */
    sampling_word sampling;
    /** Which of its members, counted from 1, is the first a model has none of, 0 for none. */
    size_t unknown_member;
} provider_model;

/**
 * One item of the `providers` setting. `id`, `label` and `base_url` are NULL when the item has no such text. An
 * provider with a `problem` is configured and never served.
 */
typedef struct provider {
    const char *id;
    const char *label;
    const char *base_url;
    const char *format_name;
    /** The wire format it speaks, NULL when `format_name` names none. */
    const wire_format *format;
    /** NULL or empty for the format as its vendor has it now, PROVIDER_DIALECT_OLDER for a server that lags behind. */
    const char *dialect;
    /** The entry of services.json it was added from, NULL for one the user wrote. */
    const char *service_id;
    /** That entry, NULL when there is none of the name. */
    const spisor_value *service;
    /** What its requests carry beside the format's own headers, as named_headers.h reads it; NULL for nothing. */
    const spisor_value *headers;
    /** What counts for each model that names none of its own. */
    provider_sizes sizes;
    /** What counts for each model that has no list of its own, an empty one as none. */
    effort_list efforts;
    sampling_word sampling;
    /** Which of its members, counted from 1, is the first a provider has none of, 0 for none. */
    size_t unknown_member;
    provider_model *models;
    size_t model_count;
    /** What `http` tells the user of a base url whose requests others in the network can read, its own; else NULL. */
    const char *clear_note;
    /** Holds nothing as it was typed but a valid id, since the log and the answers of requests carry it on. */
    char *problem;
} provider;

/** The providers in the order they are configured, their texts held by the setting's own tree. */
typedef struct provider_list {
    provider *items;
    size_t count;
    spisor_value_tree setting;
} provider_list;

/**
 * Reads the setting's value into `list`, freed with provider_list_release, each provider checked by provider_rules.
 *
 * @param services what the providers' services are looked up in, outliving `list`; NULL for none.
 * @param setting the value read, moved into the list whatever is answered.
 * @return OK; REFUSED for a value that is no list or a `http` that cannot tell what travels in clear; OUT_OF_MEMORY;
 * `list` empty unless OK.
 */
spisor_status provider_list_read(const runtime_http *http, const service_list *services, spisor_value_tree *setting,
                                 provider_list *list, spisor_refusal *refusal);

void provider_list_release(provider_list *list);

#endif
