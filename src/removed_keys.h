#ifndef CUSTOM_PROVIDER_REMOVED_KEYS_H
#define CUSTOM_PROVIDER_REMOVED_KEYS_H

/**
 * @file
 * Which endpoints were ever given a key, in `<accounts folder>/keys.json`, since the host's secrets cannot be listed,
 * so the key of an endpoint removed from the settings is deleted instead of kept with nothing that names it.
 */

#include "provider.h"

/** Notes that the endpoint `id` has a key, before it is stored, so no key is stored without its note. */
spisor_status removed_keys_note(const provider_hooks *hooks, const char *id, spisor_refusal *refusal);

/** Drops the note of `id`, once its key is removed. */
spisor_status removed_keys_drop(const provider_hooks *hooks, const char *id, spisor_refusal *refusal);

/**
 * Reads the settings and deletes the key of every noted endpoint they no longer hold, an unusable one being held; a
 * key that cannot be deleted is logged and stays noted, and settings that cannot be read delete nothing.
 *
 * @return as provider_settings_read, whose `settings` it fills.
 */
spisor_status removed_keys_delete(const provider_hooks *hooks, provider_settings *settings, spisor_refusal *refusal);

#endif
