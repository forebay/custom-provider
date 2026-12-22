#ifndef CUSTOM_PROVIDER_NOTED_KEYS_H
#define CUSTOM_PROVIDER_NOTED_KEYS_H

/**
 * @file
 * Which endpoints were given a key, in `<accounts folder>/keys.json`: the host's secrets cannot be listed, so without
 * it nothing could name the key of an endpoint the settings no longer hold.
 *
 * @implNote Such a key is only ever listed, never deleted unasked. Every application has endpoints of its own while all
 * share the keys, and a settings file that is damaged for a while reads as one without endpoints.
 */

#include "cJSON.h"
#include "provider.h"

/** Notes that the endpoint `id` has a key, before it is stored, so no key is stored without its note. */
spisor_status noted_keys_add(const provider_hooks *hooks, const char *id, spisor_refusal *refusal);

/** Drops the note of `id`, once its key is removed. */
spisor_status noted_keys_drop(const provider_hooks *hooks, const char *id, spisor_refusal *refusal);

/**
 * Adds to `answer` a list `keysWithoutEndpoint` of the noted ids that have a key and name no endpoint, when there are
 * any. An id an endpoint spells in another case is left out, since on Windows the two name one secret.
 */
spisor_status noted_keys_list(const provider_hooks *hooks, const endpoint_list *endpoints, cJSON *answer,
                              spisor_refusal *refusal);

#endif
