#ifndef CUSTOM_PROVIDER_SETTINGS_H
#define CUSTOM_PROVIDER_SETTINGS_H

#include <stdint.h>

#include "endpoint_list.h"

#define PROVIDER_NUMBER_SETTINGS 3

/** Where the settings are read from: the host's config in the plugin, a JSON record in a test. */
typedef struct setting_source {
    void *data;
    /**
     * Builds the setting `key` into the empty `tree`, which the caller frees with spisor_value_release; a root of kind
     * NONE when the key is neither stored nor defaulted. OK; REFUSED when the settings cannot be read; OUT_OF_MEMORY.
     */
    spisor_status (*read)(void *data, const char *key, spisor_value_tree *tree);
    /** What the endpoints' services are looked up in, NULL for none. */
    const service_list *services;
} setting_source;

/** The configuration, read afresh for every call, so a change holds without a restart. */
typedef struct provider_settings {
    endpoint_list endpoints;
    /** How long an upstream may send nothing before a request to it is given up. */
    uint32_t idle_milliseconds;
    /** How long a request may take in all, so an endpoint sending a byte now and then does not hold it for good. */
    uint32_t request_milliseconds;
    /** The most bytes of a whole answer that are read, and of a stream that yield no event. */
    size_t body_limit;
    /** What is wrong with the numbers a default stands in for. */
    char *problems[PROVIDER_NUMBER_SETTINGS];
    size_t problem_count;
} provider_settings;

/** OK; REFUSED naming a setting that cannot be read; OUT_OF_MEMORY. `settings` is released whatever it answers. */
spisor_status provider_settings_read(const setting_source *source, const runtime_http *http,
                                     provider_settings *settings, spisor_refusal *refusal);

/**
 * The list an endpoint stands in while its user is asked for its models, read as `endpoints` is; empty unless OK, and while
 * nobody is asked.
 */
spisor_status provider_asked_read(const setting_source *source, const runtime_http *http, endpoint_list *asked,
                                  spisor_refusal *refusal);

void provider_settings_release(provider_settings *settings);

#endif
