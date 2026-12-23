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

#include "provider.h"

/** Notes that the endpoint `id` has a key, before it is stored, so no key is stored without its note. */
spisor_status noted_keys_add(const provider_hooks *hooks, const char *id, spisor_refusal *refusal);

/** Drops the note of `id`, once its key is removed. */
spisor_status noted_keys_drop(const provider_hooks *hooks, const char *id, spisor_refusal *refusal);

/** Takes a noted id that has a key and names no endpoint; 0 when memory ran out. */
typedef int (*noted_key_listed)(void *data, const char *id);

/**
 * Calls `listed` with each noted id that has a key and names no endpoint. An id an endpoint spells in another case is
 * left out, since on Windows the two name one secret.
 */
spisor_status noted_keys_list(const provider_hooks *hooks, const endpoint_list *endpoints, noted_key_listed listed,
                              void *data, spisor_refusal *refusal);

#endif
