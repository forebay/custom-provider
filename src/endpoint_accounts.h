#ifndef CUSTOM_PROVIDER_ENDPOINT_ACCOUNTS_H
#define CUSTOM_PROVIDER_ENDPOINT_ACCOUNTS_H

#include "account_store.h"
#include "patient_lock.h"

/**
 * @file
 * One store per endpoint, `endpoint.<id>.json`, whose one account stands for the endpoint's key and carries its
 * cooldown, never the key itself.
 *
 * Every function here but endpoint_accounts_look is called while its endpoint's lock is held, since each reads the store and then writes what it
 * read: without it, a new key would get back the cooldown another process had just read of the old one.
 *
 * @implNote The file's prefix keeps an endpoint called `con` or `nul` from naming a Windows device.
 */

/**
 * Takes the lock of the endpoint `id` as patient_lock_take does, making the accounts' folder first. It is held over a
 * few files alone, never over the host's secrets, which may ask the user.
 *
 * @return OK; REFUSED when the lock's file cannot be made or the waiter was over; OUT_OF_MEMORY.
 */
spisor_status endpoint_accounts_lock(const endpoint_accounts *accounts, const char *id, const lock_waiter *waiter,
                                     patient_lock **lock, spisor_refusal *refusal);

/**
 * Whether an endpoint's key may be used now, and when not, when it frees, unknown for one that is disabled, and the
 * status, 401 or 403, the upstream refused it with when that is why it cools, 0 for a limit; and when the key was last
 * set or removed, 0 for never, as endpoint_accounts_renew marked it.
 */
typedef struct endpoint_claim {
    int available;
    int knows_available_at;
    double available_at;
    uint32_t refused_status;
    double set_at;
} endpoint_claim;

/**
 * How an endpoint's key stands: whether the user paused it, the status it was last refused with, 0 once a request after
 * that was not refused, and until when a limit holds, 0 for none.
 */
typedef struct endpoint_standing {
    int paused;
    uint32_t refused_status;
    double limited_until;
} endpoint_standing;

/** How a request on an endpoint's key went. */
typedef struct endpoint_report {
    /** FOREBAY_ACCOUNTS_RATE_LIMITED, or ERROR for a key the upstream refused; any other says nothing of the key. */
    uint32_t outcome;
    double now;
    int has_reset_at;
    double reset_at;
    /** The status the upstream answered. */
    int64_t status;
} endpoint_report;

/**
 * Claims the key of the endpoint `id` at `now`, making its store first; OK, REFUSED or OUT_OF_MEMORY. A clock that went
 * back since the key was last seen, also over a restart, leaves of its cooldown what was left then.
 */
spisor_status endpoint_accounts_claim(const endpoint_accounts *accounts, const char *id, double now,
                                      endpoint_claim *claim, spisor_refusal *refusal);

/**
 * Records how a request went: a rate limit cools the key until its reset, but a day at most, since a limit may be
 * raised long before the time it names; a refused key for under a second; and neither shortens a cooldown that runs.
 * Nothing is recorded when the key was set or removed since the request claimed it, `set_at` being its claim's.
 *
 * @implNote A success is not recorded: a key is asked only while it does not cool, so a cooldown a success finds began
 * after its request did, and clearing it would send the next request into the limit.
 */
spisor_status endpoint_accounts_report(const endpoint_accounts *accounts, const char *id,
                                       const endpoint_report *report, double set_at, spisor_refusal *refusal);

/**
 * Forgets the endpoint's cooldown once its key was set or removed, so a new key starts usable, and marks when, so no
 * request on the key before it reports on this one. One the user paused stays paused.
 */
spisor_status endpoint_accounts_renew(const endpoint_accounts *accounts, const char *id, double now,
                                      spisor_refusal *refusal);

/** Pauses the endpoint `id`, so its key is claimed no more, or resumes it with the limit it still has. */
spisor_status endpoint_accounts_pause(const endpoint_accounts *accounts, const char *id, int paused,
                                      spisor_refusal *refusal);

/** How the endpoint `id` stands at `now`, read alone and so without its lock; one never asked stands clear. */
spisor_status endpoint_accounts_look(const endpoint_accounts *accounts, const char *id, double now,
                                     endpoint_standing *standing, spisor_refusal *refusal);

#endif
