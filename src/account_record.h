#ifndef CUSTOM_CONNECTOR_ACCOUNT_RECORD_H
#define CUSTOM_CONNECTOR_ACCOUNT_RECORD_H

/** @file One account as a provider's store keeps it: the members this plugin reads and writes, some the accounts service's own. */

#include "account_store.h"

/**
 * When the clock last saw an account, when it was last asked, until when it cools and the status it was refused with when that is why, 0 for a
 * limit; when its key was last set, and its place, lower first.
 */
typedef struct account_state {
    double seen_at;
    double asked_at;
    double cooling_until;
    uint32_t refused_status;
    double set_at;
    double rank;
} account_state;

/** What to lay over an account, each NULL to leave as it is. */
typedef struct account_changes {
    const double *seen_at;
    const double *asked_at;
    const double *cooling_until;
    const spisor_value *model_rests;
    const double *set_at;
    const double *rank;
    const char *name;
    const char *reason;
} account_changes;

/** Lays the changes over the account, adding it when the store has none. */
spisor_status account_record_write(const provider_accounts *accounts, const char *store, const char *account,
                                   const account_changes *changes, spisor_refusal *refusal);

/** Lists the store; the answer is released with account_records_release whatever is answered. */
spisor_status account_records_list(const provider_accounts *accounts, const char *store, forebay_accounts_list_answer *listed,
                                   spisor_refusal *refusal);

void account_records_release(const provider_accounts *accounts, forebay_accounts_list_answer *listed);

/** The record's id, NULL for none. */
const char *account_record_id(const spisor_value *record);

/** The name the user gave it, NULL for none and for an empty one. */
const char *account_record_name(const spisor_value *record);

account_state account_record_state(const spisor_value *record);

/** When the cooldown ends on a clock that says `now` and may have gone back since the account was last seen. */
double account_state_cools_until(const account_state *state, double now);

/** The reason an account cools for that the upstream refused with `status`, NULL for a status that says nothing of it. */
const char *account_refusal_reason(int64_t status);

#endif
