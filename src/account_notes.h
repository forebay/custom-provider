#ifndef CUSTOM_CONNECTOR_ACCOUNT_NOTES_H
#define CUSTOM_CONNECTOR_ACCOUNT_NOTES_H

#include "account_store.h"

/**
 * @file
 * Which accounts of which providers were given a key, in `<accounts folder>/keys.json`: the host's secrets cannot be listed, so
 * without it nothing could name the key of a provider the settings no longer hold, or of an account whose store was lost.
 *
 * Adding and dropping is done while the provider's lock is held, since each reads the note and then writes what it read.
 */

/** Room for the digits of an account's id. */
#define PROVIDER_ACCOUNT_BYTES 12

/** Whether `id` is one this plugin gives: digits that fit, not led by a zero. */
int is_account_id(const char *id);

/** The noted accounts of one provider, freed with noted_accounts_free. */
typedef struct noted_accounts {
    char (*ids)[PROVIDER_ACCOUNT_BYTES];
    size_t count;
} noted_accounts;

/** The path of the notes, freed by the caller; NULL out of memory. */
char *account_notes_path(const provider_accounts *accounts);

/** The noted accounts of the provider `id`, none for notes that cannot be read; OK, REFUSED or OUT_OF_MEMORY. */
spisor_status account_notes_read(const provider_accounts *accounts, const char *id, noted_accounts *noted,
                                 spisor_refusal *refusal);

void noted_accounts_free(noted_accounts *noted);

int noted_accounts_hold(const noted_accounts *noted, const char *account);

/** Notes that the account has a key, before it is stored, so no key is stored without its note. */
spisor_status account_notes_add(const provider_accounts *accounts, const char *id, const char *account,
                                spisor_refusal *refusal);

/** Drops the account's note once its key is removed, and the provider's with its last. */
spisor_status account_notes_drop(const provider_accounts *accounts, const char *id, const char *account,
                                 spisor_refusal *refusal);

#endif
