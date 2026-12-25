#ifndef CUSTOM_CONNECTOR_PROVIDER_ACCOUNTS_H
#define CUSTOM_CONNECTOR_PROVIDER_ACCOUNTS_H

#include "account_notes.h"
#include "model_rests.h"
#include "patient_lock.h"

/**
 * @file
 * One store per provider, `provider.<id>.json`, with an account for each of the provider's keys: its cooldown, the name the
 * user gave it and its place in their order, never the key itself. An account's id is a number, the first `1`, so nothing
 * the user typed is in a log or in the name of a secret.
 *
 * Every function here but provider_accounts_list is called while its provider's lock is held, since each reads the store and
 * then writes what it read: without it, a new key would get back the cooldown another process had just read of the old one.
 *
 * @implNote The file's prefix keeps a provider called `con` or `nul` from naming a Windows device.
 */

/** The account a provider has while its store names none, so a lost store does not lose the first key. */
#define PROVIDER_FIRST_ACCOUNT "1"

/**
 * Takes the lock of the provider `id` as patient_lock_take does, making the accounts' folder first. It is held over a
 * few files alone, never over the host's secrets, which may ask the user.
 *
 * @return OK; REFUSED when the lock's file cannot be made or the waiter was over; OUT_OF_MEMORY.
 */
spisor_status provider_accounts_lock(const provider_accounts *accounts, const char *id, const lock_waiter *waiter,
                                     patient_lock **lock, spisor_refusal *refusal);

/**
 * The same for what the user does to the provider's accounts, held from the first look at them to the last write: another's
 * action then finds what this one left. No request takes it, so it may be held over the secrets.
 */
spisor_status provider_actions_lock(const provider_accounts *accounts, const char *id, const lock_waiter *waiter,
                                    patient_lock **lock, spisor_refusal *refusal);

/**
 * One account as it stands: its `name`, NULL for none, the status it was last refused with, 0 once a request after that was
 * not refused, until when it rests, 0 for not at all, and whether a limit is why; the models it rests for alone; and when it was
 * last asked, 0 for never.
 */
typedef struct provider_account {
    char id[PROVIDER_ACCOUNT_BYTES];
    char *name;
    uint32_t refused_status;
    double resting_until;
    int is_limited;
    model_rests models;
    double asked_at;
    /** Whether the store holds it; the first account and one whose key is noted are listed without. */
    int is_stored;
    double rank;
} provider_account;

/** A provider's accounts in the order the user has them asked. */
typedef struct provider_account_list {
    provider_account *items;
    size_t count;
} provider_account_list;

/** The accounts of the provider `id` at `now`, at least one, read alone and so without the lock; empty unless OK. */
spisor_status provider_accounts_list(const provider_accounts *accounts, const char *id, double now,
                                     provider_account_list *list, spisor_refusal *refusal);

/**
 * Has the list say how the accounts stand for one model: one limited for it rests, and one the vendor refused it stands behind
 * the others.
 */
void provider_accounts_look_at_model(provider_account_list *list, const char *model);

/** Frees the list and empties it. */
void provider_accounts_free(provider_account_list *list);

/** The account of that id, NULL for none. */
const provider_account *provider_accounts_find(const provider_account_list *list, const char *account);

/** How the provider's store stands, without which no request can be served; OK or OUT_OF_MEMORY. */
spisor_status provider_accounts_condition(const provider_accounts *accounts, const char *id, store_condition *condition);

/**
 * Replaces a damaged store, or damaged notes, by an empty one: the accounts whose keys are noted are back, without their names,
 * their order and what they rest for.
 */
spisor_status provider_accounts_mend(const provider_accounts *accounts, const char *id, spisor_refusal *refusal);

/**
 * Whether an account may be used now, and when not, when it frees, unknown for one that is not there; the status the
 * upstream refused it with when that is why it rests, 0 for a limit; and when its key was last set, 0 for never, as
 * provider_accounts_renew marked it.
 */
typedef struct provider_claim {
    int available;
    int knows_available_at;
    double available_at;
    uint32_t refused_status;
    double set_at;
} provider_claim;

/** How a request on an account went. */
typedef struct provider_report {
    /**
     * FOREBAY_ACCOUNTS_RATE_LIMITED, or ERROR for a key the upstream refused and for an account without credit; any other
     * says nothing of the account.
     */
    uint32_t outcome;
    double now;
    int has_reset_at;
    double reset_at;
    /** The status the upstream answered, 402 for any that said that the account has no credit. */
    int64_t status;
    /** Whether it says that the key is no good, whatever the status. */
    int is_key_refused;
    /** The model asked for, by its name at the provider, and whether the vendor refused the account that model alone. */
    const char *model;
    int is_model_refused;
    /** Whether a limit is the account's as a whole rather than the model's. */
    int is_account_limited;
} provider_report;

/**
 * Claims the account for the model at `now`, adding one the store lost; OK, REFUSED or OUT_OF_MEMORY. A clock that went back
 * since the account was last seen, also over a restart, leaves of its cooldown what was left then.
 */
spisor_status provider_accounts_claim(const provider_accounts *accounts, const char *id, const char *account, const char *model,
                                      double now, provider_claim *claim, spisor_refusal *refusal);

/**
 * Records how a request went: a rate limit rests the account for its model until its reset, but a day at most, since a limit may be
 * raised long before the time it names; a refused model has it asked last for that model for ten minutes; an account without credit ten minutes; and a refused key under a second when it
 * is the provider's only one, else under a minute, so that not every request is sent to it before another. None shortens a
 * cooldown that runs. Nothing is recorded when the key was set or removed since the request claimed it, `set_at` being its
 * claim's.
 *
 * @implNote A success is not recorded: an account is asked only while it does not rest, so a cooldown a success finds began
 * after its request did, and clearing it would send the next request into the limit.
 */
spisor_status provider_accounts_report(const provider_accounts *accounts, const char *id, const char *account,
                                       const provider_report *report, double set_at, spisor_refusal *refusal);

/**
 * Forgets the account's cooldown once its key was set, so a new key starts usable, and marks when, so no request on the
 * key before it reports on this one. Its name and its place stay.
 */
spisor_status provider_accounts_renew(const provider_accounts *accounts, const char *id, const char *account, double now,
                                      spisor_refusal *refusal);

/**
 * Adds an account behind the others, `name` NULL for none, its id into `account`. Where the first account has no key it is
 * that one, as `is_first_free` says, since the secrets alone tell it.
 */
spisor_status provider_accounts_add(const provider_accounts *accounts, const char *id, const char *name, int is_first_free,
                                    double now, char account[PROVIDER_ACCOUNT_BYTES], spisor_refusal *refusal);

/** Forgets the account; OK also when there is none of that id. */
spisor_status provider_accounts_remove(const provider_accounts *accounts, const char *id, const char *account,
                                       spisor_refusal *refusal);

/** Puts the account before all others of the provider. */
spisor_status provider_accounts_put_first(const provider_accounts *accounts, const char *id, const char *account, double now,
                                          spisor_refusal *refusal);

#endif
