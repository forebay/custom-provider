#ifndef CUSTOM_CONNECTOR_NOTED_KEYS_H
#define CUSTOM_CONNECTOR_NOTED_KEYS_H

/**
 * @file
 * The keys of providers the settings no longer hold, found by account_notes.h.
 *
 * @implNote Such a key is only ever listed, never deleted unasked. Every application has providers of its own while all
 * share the keys, and a settings file that is damaged for a while reads as one without providers.
 */

#include "connector.h"

/** Takes a noted id that has a key and names no provider; 0 when memory ran out. */
typedef int (*noted_key_listed)(void *data, const char *id);

/**
 * Calls `listed` with each noted id that has a key and names no provider. An id a provider spells in another case is
 * left out, since on Windows the two name one secret. REFUSED, with the first reason, once every other was listed when
 * a key could not be read.
 */
spisor_status noted_keys_list(const connector_hooks *hooks, const provider_list *providers, noted_key_listed listed,
                              void *data, spisor_refusal *refusal);

#endif
