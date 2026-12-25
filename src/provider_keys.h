#ifndef CUSTOM_CONNECTOR_PROVIDER_KEYS_H
#define CUSTOM_CONNECTOR_PROVIDER_KEYS_H

#include "provider_list.h"
#include "weivel/services.h"

/**
 * The key of a provider's account, kept in the host's secrets as `provider.<id>.key.<account>`, the origin it was set for before it, into
 * `*key`, freed with provider_key_release. OK; NONE when it has none or its base url now names another origin, which
 * the key is not for; REFUSED when the secrets cannot be read; OUT_OF_MEMORY.
 */
spisor_status provider_key_read(const weivel_standard_secrets *secrets, const provider *asked, const char *account,
                                char **key, spisor_refusal *refusal);

/** Whether a key is kept for the account of the provider `id`, whatever its origin: OK; NONE; REFUSED; OUT_OF_MEMORY. */
spisor_status provider_key_find(const weivel_standard_secrets *secrets, const char *id, const char *account,
                                spisor_refusal *refusal);

/** Whether it is what provider_key_choose answers where no key was given. */
int provider_key_is_stand_in(const char *key);

/** Overwrites the key's bytes and frees it. NULL does nothing. */
void provider_key_release(char *key);

/**
 * The key to send to a provider being added, into `*chosen`, borrowed: the one given, or a stand-in where it was left out
 * and the provider may have no use for one: as its service says, or as its user knows who typed the address. REFUSED, never
 * naming the key, for one no header can carry and where a service needs one.
 */
spisor_status provider_key_choose(const provider *asked, const char *given, const char **chosen, spisor_refusal *refusal);

/**
 * Stores the key for the origin of the provider's base url. OK; REFUSED for a key no header can carry, never naming it,
 * or when the secrets cannot be written; OUT_OF_MEMORY.
 */
spisor_status provider_key_store(const weivel_standard_secrets *secrets, const provider *asked, const char *account,
                                 const char *key, spisor_refusal *refusal);

/** Removes the account's key; OK, also when it has none, REFUSED when it cannot be, or OUT_OF_MEMORY. */
spisor_status provider_key_remove(const weivel_standard_secrets *secrets, const char *id, const char *account,
                                  spisor_refusal *refusal);

#endif
