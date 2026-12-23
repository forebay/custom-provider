#ifndef CUSTOM_PROVIDER_ACCOUNT_STORE_H
#define CUSTOM_PROVIDER_ACCOUNT_STORE_H

/** @file The stores of forebay-library's accounts service this plugin keeps, and the changes it makes to one. */

#include "forebay/accounts.h"

/** The accounts service and the folder the stores are in, both outliving it. */
typedef struct endpoint_accounts {
    const forebay_accounts_definition *service;
    const char *folder;
} endpoint_accounts;

/** The path of the store `name`, its folder made, freed by the caller; OK, REFUSED or OUT_OF_MEMORY. */
spisor_status account_store_path(const endpoint_accounts *accounts, const char *name, char **store,
                                 spisor_refusal *refusal);

/** The path of the store `name` to read it alone, no folder made for it, freed by the caller; NULL out of memory. */
char *account_store_named(const endpoint_accounts *accounts, const char *name);

/** Answers a call's status, what it was refused with moved into `refusal` as the plugin's own. */
spisor_status account_store_relayed(const endpoint_accounts *accounts, spisor_status status, spisor_refusal *given,
                                    spisor_refusal *refusal);

/** Lays `account`, a record with an `id`, over the stored one, or adds it. */
spisor_status account_store_write(const endpoint_accounts *accounts, const char *store, const spisor_value *account,
                                  spisor_refusal *refusal);

/** Drops the account `id`; OK also when the store holds none. */
spisor_status account_store_remove(const endpoint_accounts *accounts, const char *store, const char *id,
                                   spisor_refusal *refusal);

/**
 * Whether a store is there that the accounts service cannot read, into `*damaged`: it lists as empty and refuses every claim.
 * OK or OUT_OF_MEMORY.
 */
spisor_status account_store_is_damaged(const char *store, int *damaged);

/** Empties a damaged store, what it held kept beside it as `<store>.damaged`; one that is not is left as it is. */
spisor_status account_store_mend(const char *store, spisor_refusal *refusal);

#endif
