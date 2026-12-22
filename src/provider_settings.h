#ifndef CUSTOM_PROVIDER_SETTINGS_H
#define CUSTOM_PROVIDER_SETTINGS_H

#include <stdint.h>

#include "endpoint_list.h"

/** Where the settings are read from: the host's config in the plugin, a JSON record in a test. */
typedef struct setting_source {
    void *data;
    /**
     * Builds the setting `key` into the empty `tree`, which the caller frees with spisor_value_release; a root of kind
     * NONE when the key is neither stored nor defaulted. OK; REFUSED when the settings cannot be read; OUT_OF_MEMORY.
     */
    spisor_status (*read)(void *data, const char *key, spisor_value_tree *tree);
} setting_source;

/** The configuration, read afresh for every call, so a change holds without a restart. */
typedef struct provider_settings {
    endpoint_list endpoints;
    /** How long an upstream may send nothing before a request to it is given up. */
    uint32_t idle_milliseconds;
    /** The most bytes of a whole answer that are read, and of a stream that yield no event. */
    size_t body_limit;
} provider_settings;

/** OK with `settings` freed by provider_settings_release; REFUSED naming the setting to repair; OUT_OF_MEMORY. */
spisor_status provider_settings_read(const setting_source *source, provider_settings *settings,
                                     spisor_refusal *refusal);

void provider_settings_release(provider_settings *settings);

#endif
