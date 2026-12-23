#ifndef CUSTOM_PROVIDER_NOTED_KEYS_H
#define CUSTOM_PROVIDER_NOTED_KEYS_H

/**
 * @file
 * The keys of endpoints the settings no longer hold, found by account_notes.h.
 *
 * @implNote Such a key is only ever listed, never deleted unasked. Every application has endpoints of its own while all
 * share the keys, and a settings file that is damaged for a while reads as one without endpoints.
 */

#include "provider.h"

/** Takes a noted id that has a key and names no endpoint; 0 when memory ran out. */
typedef int (*noted_key_listed)(void *data, const char *id);

/**
 * Calls `listed` with each noted id that has a key and names no endpoint. An id an endpoint spells in another case is
 * left out, since on Windows the two name one secret.
 */
spisor_status noted_keys_list(const provider_hooks *hooks, const endpoint_list *endpoints, noted_key_listed listed,
                              void *data, spisor_refusal *refusal);

#endif
