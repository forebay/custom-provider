#ifndef CUSTOM_PROVIDER_KEYED_ACCOUNTS_H
#define CUSTOM_PROVIDER_KEYED_ACCOUNTS_H

/** @file An endpoint's accounts beside which of them have a key, which the host's secrets alone tell. */

#include "endpoint_list.h"
#include "provider.h"

/** What an account has: no key, a key, or what is sent to a server that checks none. */
typedef enum account_key { KEY_MISSING = 0, KEY_THERE = 1, KEY_NOT_GIVEN = 2 } account_key;

/** The accounts and, for each, which account_key it has; freed with keyed_accounts_free. */
typedef struct keyed_accounts {
    endpoint_account_list list;
    account_key *has_key;
} keyed_accounts;

/**
 * The endpoint's accounts, a key counting only for the origin of its base url. One the store does not hold is left out when it
 * has no key and there are others; `accounts` is empty unless OK.
 */
spisor_status keyed_accounts_of(const provider_hooks *hooks, const endpoint *item, keyed_accounts *accounts,
                                spisor_refusal *refusal);

/** The same as they stand for one model, by its name at the endpoint, NULL for none. */
spisor_status keyed_accounts_for_model(const provider_hooks *hooks, const endpoint *item, const char *model,
                                       keyed_accounts *accounts, spisor_refusal *refusal);

/** The accounts of the endpoint `id`, configured or not, a key counting whatever its origin. */
spisor_status keyed_accounts_kept(const provider_hooks *hooks, const char *id, keyed_accounts *accounts,
                                  spisor_refusal *refusal);

/** How many have a key or need none. */
size_t keyed_accounts_count(const keyed_accounts *accounts);

void keyed_accounts_free(keyed_accounts *accounts);

/** `account 2 (work)` as a sentence names it, `account 2` for one without a name; freed by the caller, NULL out of memory. */
char *account_told(const endpoint_account *account);

#endif
