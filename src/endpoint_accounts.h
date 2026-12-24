#ifndef CUSTOM_PROVIDER_ENDPOINT_ACCOUNTS_H
#define CUSTOM_PROVIDER_ENDPOINT_ACCOUNTS_H

#include "account_notes.h"
#include "model_rests.h"
#include "patient_lock.h"

/**
 * @file
 * One store per endpoint, `endpoint.<id>.json`, with an account for each of the endpoint's keys: its cooldown, the name the
 * user gave it and its place in their order, never the key itself. An account's id is a number, the first `1`, so nothing
 * the user typed is in a log or in the name of a secret.
 *
 * Every function here but endpoint_accounts_list is called while its endpoint's lock is held, since each reads the store and
 * then writes what it read: without it, a new key would get back the cooldown another process had just read of the old one.
 *
 * @implNote The file's prefix keeps an endpoint called `con` or `nul` from naming a Windows device.
 */

/** The account an endpoint has while its store names none, so a lost store does not lose the first key. */
#define ENDPOINT_FIRST_ACCOUNT "1"

/**
 * Takes the lock of the endpoint `id` as patient_lock_take does, making the accounts' folder first. It is held over a
 * few files alone, never over the host's secrets, which may ask the user.
 *
 * @return OK; REFUSED when the lock's file cannot be made or the waiter was over; OUT_OF_MEMORY.
 */
spisor_status endpoint_accounts_lock(const endpoint_accounts *accounts, const char *id, const lock_waiter *waiter,
                                     patient_lock **lock, spisor_refusal *refusal);

/**
 * The same for what the user does to the endpoint's accounts, held from the first look at them to the last write: another's
 * action then finds what this one left. No request takes it, so it may be held over the secrets.
 */
spisor_status endpoint_actions_lock(const endpoint_accounts *accounts, const char *id, const lock_waiter *waiter,
                                    patient_lock **lock, spisor_refusal *refusal);

/**
 * One account as it stands: its `name`, NULL for none, the status it was last refused with, 0 once a request after that was
 * not refused, until when it rests, 0 for not at all, and whether a limit is why; the models it rests for alone; and when it was
 * last asked, 0 for never.
 */
typedef struct endpoint_account {
    char id[ENDPOINT_ACCOUNT_BYTES];
    char *name;
    uint32_t refused_status;
    double resting_until;
    int is_limited;
    model_rests models;
    double asked_at;
    /** Whether the store holds it; the first account and one whose key is noted are listed without. */
    int is_stored;
    double rank;
} endpoint_account;

/** An endpoint's accounts in the order the user has them asked. */
typedef struct endpoint_account_list {
    endpoint_account *items;
    size_t count;
} endpoint_account_list;

/** The accounts of the endpoint `id` at `now`, at least one, read alone and so without the lock; empty unless OK. */
spisor_status endpoint_accounts_list(const endpoint_accounts *accounts, const char *id, double now,
                                     endpoint_account_list *list, spisor_refusal *refusal);

/**
 * Has the list say how the accounts stand for one model: one limited for it rests, and one the vendor refused it stands behind
 * the others.
 */
void endpoint_accounts_look_at_model(endpoint_account_list *list, const char *model);

/** Frees the list and empties it. */
void endpoint_accounts_free(endpoint_account_list *list);

/** The account of that id, NULL for none. */
const endpoint_account *endpoint_accounts_find(const endpoint_account_list *list, const char *account);

/** How the endpoint's store stands, without which no request can be served; OK or OUT_OF_MEMORY. */
spisor_status endpoint_accounts_condition(const endpoint_accounts *accounts, const char *id, store_condition *condition);

/**
 * Replaces a damaged store, or damaged notes, by an empty one: the accounts whose keys are noted are back, without their names,
 * their order and what they rest for.
 */
spisor_status endpoint_accounts_mend(const endpoint_accounts *accounts, const char *id, spisor_refusal *refusal);

/**
 * Whether an account may be used now, and when not, when it frees, unknown for one that is not there; the status the
 * upstream refused it with when that is why it rests, 0 for a limit; and when its key was last set, 0 for never, as
 * endpoint_accounts_renew marked it.
 */
typedef struct endpoint_claim {
    int available;
    int knows_available_at;
    double available_at;
    uint32_t refused_status;
    double set_at;
} endpoint_claim;

/** How a request on an account went. */
typedef struct endpoint_report {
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
    /** The model asked for, by its name at the endpoint, and whether the vendor refused the account that model alone. */
    const char *model;
    int is_model_refused;
    /** Whether a limit is the account's as a whole rather than the model's. */
    int is_account_limited;
} endpoint_report;

/**
 * Claims the account for the model at `now`, adding one the store lost; OK, REFUSED or OUT_OF_MEMORY. A clock that went back
 * since the account was last seen, also over a restart, leaves of its cooldown what was left then.
 */
spisor_status endpoint_accounts_claim(const endpoint_accounts *accounts, const char *id, const char *account, const char *model,
                                      double now, endpoint_claim *claim, spisor_refusal *refusal);

/**
 * Records how a request went: a rate limit rests the account for its model until its reset, but a day at most, since a limit may be
 * raised long before the time it names; a refused model has it asked last for that model for ten minutes; an account without credit ten minutes; and a refused key under a second when it
 * is the endpoint's only one, else under a minute, so that not every request is sent to it before another. None shortens a
 * cooldown that runs. Nothing is recorded when the key was set or removed since the request claimed it, `set_at` being its
 * claim's.
 *
 * @implNote A success is not recorded: an account is asked only while it does not rest, so a cooldown a success finds began
 * after its request did, and clearing it would send the next request into the limit.
 */
spisor_status endpoint_accounts_report(const endpoint_accounts *accounts, const char *id, const char *account,
                                       const endpoint_report *report, double set_at, spisor_refusal *refusal);

/**
 * Forgets the account's cooldown once its key was set, so a new key starts usable, and marks when, so no request on the
 * key before it reports on this one. Its name and its place stay.
 */
spisor_status endpoint_accounts_renew(const endpoint_accounts *accounts, const char *id, const char *account, double now,
                                      spisor_refusal *refusal);

/**
 * Adds an account behind the others, `name` NULL for none, its id into `account`. Where the first account has no key it is
 * that one, as `is_first_free` says, since the secrets alone tell it.
 */
spisor_status endpoint_accounts_add(const endpoint_accounts *accounts, const char *id, const char *name, int is_first_free,
                                    double now, char account[ENDPOINT_ACCOUNT_BYTES], spisor_refusal *refusal);

/** Forgets the account; OK also when there is none of that id. */
spisor_status endpoint_accounts_remove(const endpoint_accounts *accounts, const char *id, const char *account,
                                       spisor_refusal *refusal);

/** Puts the account before all others of the endpoint. */
spisor_status endpoint_accounts_put_first(const endpoint_accounts *accounts, const char *id, const char *account, double now,
                                          spisor_refusal *refusal);

#endif
