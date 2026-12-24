#ifndef CUSTOM_CONNECTOR_SETTINGS_H
#define CUSTOM_CONNECTOR_SETTINGS_H

#include <stdint.h>

#include "provider_list.h"

#define CONNECTOR_NUMBER_SETTINGS 3

/** Where the settings are read from: the host's config in the plugin, a JSON record in a test. */
typedef struct setting_source {
    void *data;
    /**
     * Builds the setting `key` into the empty `tree`, which the caller frees with spisor_value_release; a root of kind
     * NONE when the key is neither stored nor defaulted. OK; REFUSED when the settings cannot be read; OUT_OF_MEMORY.
     */
    spisor_status (*read)(void *data, const char *key, spisor_value_tree *tree);
    /** What the providers' services are looked up in, NULL for none. */
    const service_list *services;
} setting_source;

/** The configuration, read afresh for every call, so a change holds without a restart. */
typedef struct connector_settings {
    provider_list providers;
    /** How long an upstream may send nothing before a request to it is given up. */
    uint32_t idle_milliseconds;
    /** How long a request may take in all, so a provider sending a byte now and then does not hold it for good. */
    uint32_t request_milliseconds;
    /** The most bytes of a whole answer that are read, and of a stream that yield no event. */
    size_t body_limit;
    /** What is wrong with the numbers a default stands in for. */
    char *problems[CONNECTOR_NUMBER_SETTINGS];
    size_t problem_count;
} connector_settings;

/** OK; REFUSED naming a setting that cannot be read; OUT_OF_MEMORY. `settings` is released whatever it answers. */
spisor_status connector_settings_read(const setting_source *source, const runtime_http *http,
                                     connector_settings *settings, spisor_refusal *refusal);

/**
 * The list a provider stands in while its user is asked for its models, read as `providers` is; empty unless OK, and while
 * nobody is asked.
 */
spisor_status connector_asked_read(const setting_source *source, const runtime_http *http, provider_list *asked,
                                  spisor_refusal *refusal);

void connector_settings_release(connector_settings *settings);

#endif
