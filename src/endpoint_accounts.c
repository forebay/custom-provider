#include "endpoint_accounts.h"

#include <math.h>
#include <string.h>

#include "spisor/allocation.h"
#include "text.h"

#define KEY_ACCOUNT "key"
/** Members of the account the accounts service reads and writes too: it sets the first at every claim it grants. */
#define SEEN_MEMBER "lastUsed"
#define COOLING_MEMBER "coolingDownUntil"
#define REASON_MEMBER "cooldownReason"
#define ENABLED_MEMBER "enabled"
/** This plugin's own member of the account: when its key was last set or removed. */
#define SET_MEMBER "keySetAt"
#define KEY_REFUSED_COOLDOWN_MILLISECONDS 1000
#define RATE_LIMIT_WITHOUT_RESET_MILLISECONDS 10000
#define MOST_COOLDOWN_MILLISECONDS 86400000.0

/** The reason a refused key cools for, which keeps the status it was refused with. */
typedef struct key_refusal {
    uint32_t status;
    const char *reason;
} key_refusal;

static const key_refusal KEY_REFUSALS[] = {{401, "key refused with 401"}, {403, "key refused with 403"}};

/** The endpoint's store, its folder made, freed by the caller. */
static spisor_status store_of(const endpoint_accounts *accounts, const char *id, char **store,
                              spisor_refusal *refusal) {
    char *name = text_joined("endpoint.", id, ".json", NULL);
    spisor_status status =
        name == NULL ? SPISOR_OUT_OF_MEMORY : account_store_path(accounts, name, store, refusal);
    spisor_memory_release(name);
    return status;
}

/** @implNote The name is no store's, since the accounts service locks a store by a file named after it. */
spisor_status endpoint_accounts_lock(const endpoint_accounts *accounts, const char *id, const lock_waiter *waiter,
                                     patient_lock **lock, spisor_refusal *refusal) {
    char *path = NULL;
    char *name = text_joined("guard.", id, ".lock", NULL);
    spisor_status status = name == NULL ? SPISOR_OUT_OF_MEMORY : account_store_path(accounts, name, &path, refusal);
    if (status == SPISOR_OK) {
        status = patient_lock_take(path, waiter, lock);
        if (status == SPISOR_NONE) {
            status = spisor_refuse(refusal, "the call ended while another held the lock of the endpoint's accounts",
                                   NULL);
        } else if (status == SPISOR_REFUSED) {
            status = spisor_refuse(refusal, "the lock of an endpoint's accounts cannot be taken",
                                   "check that the plugin's folder for its accounts can be written");
        }
    }
    spisor_memory_release(path);
    spisor_memory_release(name);
    return status;
}

static spisor_entry time_entry(const char *key, double time) {
    spisor_value value = {SPISOR_VALUE_NUMBER, 0, time, NULL, 0, NULL, NULL, 0};
    spisor_entry entry = {key, strlen(key), value};
    return entry;
}

/** The times to lay over an account, and whether it is paused, each NULL to leave as it is. */
typedef struct account_times {
    const double *seen_at;
    const double *cooling_until;
    const double *set_at;
    const int *paused;
} account_times;

static spisor_entry enabled_entry(int enabled) {
    spisor_value value = {SPISOR_VALUE_BOOLEAN, enabled, 0, NULL, 0, NULL, NULL, 0};
    spisor_entry entry = {ENABLED_MEMBER, sizeof ENABLED_MEMBER - 1, value};
    return entry;
}

/** Lays what is given over the key's account, adding it when the store has none. */
static spisor_status write_account(const endpoint_accounts *accounts, const char *store, account_times times,
                                   spisor_refusal *refusal) {
    spisor_value id = {SPISOR_VALUE_TEXT, 0, 0, KEY_ACCOUNT, sizeof KEY_ACCOUNT - 1, NULL, NULL, 0};
    spisor_entry members[5] = {{"id", 2, id}};
    spisor_value account = {SPISOR_VALUE_RECORD, 0, 0, NULL, 0, NULL, members, 1};
    if (times.seen_at != NULL) {
        members[account.count++] = time_entry(SEEN_MEMBER, *times.seen_at);
    }
    if (times.cooling_until != NULL) {
        members[account.count++] = time_entry(COOLING_MEMBER, *times.cooling_until);
    }
    if (times.set_at != NULL) {
        members[account.count++] = time_entry(SET_MEMBER, *times.set_at);
    }
    if (times.paused != NULL) {
        members[account.count++] = enabled_entry(!*times.paused);
    }
    return account_store_write(accounts, store, &account, refusal);
}

/** Acquires the store's account into the claim, `*known` 0 when the store holds none that will ever free. */
static spisor_status acquire(const endpoint_accounts *accounts, const char *store, double now, endpoint_claim *claim,
                             int *known, spisor_refusal *refusal) {
    forebay_accounts_acquire_argument argument = SPISOR_INIT(forebay_accounts_acquire_argument);
    forebay_accounts_acquire_answer answer = SPISOR_INIT(forebay_accounts_acquire_answer);
    spisor_refusal given = SPISOR_INIT(spisor_refusal);
    argument.store = store;
    argument.strategy = FOREBAY_ACCOUNTS_STICKY;
    argument.now = now;
    spisor_status status = accounts->service->acquire(accounts->service->context, &argument, &answer, &given);
    claim->available = answer.kind == FOREBAY_ACCOUNTS_CLAIMED && answer.available == 1;
    claim->knows_available_at = answer.knows_available_at == 1;
    claim->available_at = answer.available_at;
    *known = claim->available || claim->knows_available_at;
    accounts->service->release_acquire_answer(accounts->service->context, &answer);
    return account_store_relayed(accounts, status, &given, refusal);
}

static spisor_status acquire_or_add(const endpoint_accounts *accounts, const char *store, double now,
                                    endpoint_claim *claim, spisor_refusal *refusal) {
    int known = 0;
    spisor_status status = acquire(accounts, store, now, claim, &known, refusal);
    if (status == SPISOR_OK && !known) {
        const account_times none = {NULL, NULL, NULL, NULL};
        status = write_account(accounts, store, none, refusal);
        if (status == SPISOR_OK) {
            status = acquire(accounts, store, now, claim, &known, refusal);
        }
    }
    return status;
}

static double number_member(const spisor_value *account, const char *key) {
    const spisor_value *value = spisor_value_member(account, key, strlen(key));
    return value != NULL && value->kind == SPISOR_VALUE_NUMBER ? value->number : 0;
}

/** The status the cooldown's reason says the key was refused with, 0 for a limit. */
static uint32_t refused_status_of(const spisor_value *account) {
    const spisor_value *reason = spisor_value_member(account, REASON_MEMBER, strlen(REASON_MEMBER));
    if (reason == NULL || reason->kind != SPISOR_VALUE_TEXT) {
        return 0;
    }
    for (size_t index = 0; index < sizeof KEY_REFUSALS / sizeof KEY_REFUSALS[0]; index++) {
        if (strcmp(reason->text, KEY_REFUSALS[index].reason) == 0) {
            return KEY_REFUSALS[index].status;
        }
    }
    return 0;
}

/** What this plugin reads of the key's account: when the clock last saw it, why and until when it cools, when it was
 * set and whether it is paused. */
typedef struct account_state {
    double seen_at;
    double cooling_until;
    uint32_t refused_status;
    double set_at;
    int paused;
} account_state;

static int is_paused(const spisor_value *account) {
    const spisor_value *enabled = spisor_value_member(account, ENABLED_MEMBER, sizeof ENABLED_MEMBER - 1);
    return enabled != NULL && enabled->kind == SPISOR_VALUE_BOOLEAN && !enabled->boolean;
}

/** Reads the key's account, all zero when the store holds none. */
static spisor_status read_state(const endpoint_accounts *accounts, const char *store, account_state *state,
                                spisor_refusal *refusal) {
    forebay_accounts_list_argument argument = SPISOR_INIT(forebay_accounts_list_argument);
    forebay_accounts_list_answer answer = SPISOR_INIT(forebay_accounts_list_answer);
    spisor_refusal given = SPISOR_INIT(spisor_refusal);
    memset(state, 0, sizeof *state);
    argument.store = store;
    spisor_status status = accounts->service->list(accounts->service->context, &argument, &answer, &given);
    if (status == SPISOR_OK && answer.count > 0) {
        state->seen_at = number_member(&answer.accounts[0], SEEN_MEMBER);
        state->refused_status = refused_status_of(&answer.accounts[0]);
        state->set_at = number_member(&answer.accounts[0], SET_MEMBER);
        state->cooling_until = number_member(&answer.accounts[0], COOLING_MEMBER);
        state->paused = is_paused(&answer.accounts[0]);
    }
    accounts->service->release_list_answer(accounts->service->context, &answer);
    return account_store_relayed(accounts, status, &given, refusal);
}

/**
 * Claims a key that cools: a clock that went back since the key was last seen moves the cooldown's end back with it,
 * so what was left of it then is left now, and one that had ended by then stays ended.
 *
 * @implNote What passed between that last sight and the change of the clock cannot be known, so it is waited again.
 */
static spisor_status claim_cooling(const endpoint_accounts *accounts, const char *store, double now,
                                   const account_state *state, endpoint_claim *claim, spisor_refusal *refusal) {
    int went_back = now < state->seen_at;
    claim->refused_status = state->refused_status;
    if (went_back) {
        claim->available_at = fmax(claim->available_at - state->seen_at, 0) + now;
        claim->available = claim->available_at <= now;
    }
    const account_times times = {&now, went_back ? &claim->available_at : NULL, NULL, NULL};
    return write_account(accounts, store, times, refusal);
}

static spisor_status claim_in(const endpoint_accounts *accounts, const char *store, double now, endpoint_claim *claim,
                              spisor_refusal *refusal) {
    account_state state;
    spisor_status status = acquire_or_add(accounts, store, now, claim, refusal);
    if (status == SPISOR_OK) {
        status = read_state(accounts, store, &state, refusal);
        claim->set_at = state.set_at;
    }
    return status == SPISOR_OK && !claim->available && claim->knows_available_at
               ? claim_cooling(accounts, store, now, &state, claim, refusal)
               : status;
}

spisor_status endpoint_accounts_claim(const endpoint_accounts *accounts, const char *id, double now,
                                      endpoint_claim *claim, spisor_refusal *refusal) {
    char *store = NULL;
    memset(claim, 0, sizeof *claim);
    spisor_status status = store_of(accounts, id, &store, refusal);
    if (status == SPISOR_OK) {
        status = claim_in(accounts, store, now, claim, refusal);
    }
    spisor_memory_release(store);
    return status;
}

static const char *refusal_reason(int64_t status) {
    return status == KEY_REFUSALS[0].status ? KEY_REFUSALS[0].reason : KEY_REFUSALS[1].reason;
}

/** Reports to the accounts service, `*cooled` 1 when that set the cooldown. */
static spisor_status report_cooldown(const endpoint_accounts *accounts, const char *store,
                                     const endpoint_report *report, int *cooled, spisor_refusal *refusal) {
    forebay_accounts_report_argument argument = SPISOR_INIT(forebay_accounts_report_argument);
    forebay_accounts_report_answer answer = SPISOR_INIT(forebay_accounts_report_answer);
    spisor_refusal given = SPISOR_INIT(spisor_refusal);
    int refused_key = report->outcome == FOREBAY_ACCOUNTS_ERROR;
    argument.store = store;
    argument.id = KEY_ACCOUNT;
    argument.outcome = report->outcome;
    argument.now = report->now;
    argument.reason = refused_key ? refusal_reason(report->status) : NULL;
    argument.has_reset_at = (uint32_t)report->has_reset_at;
    argument.reset_at = fmin(report->reset_at, report->now + MOST_COOLDOWN_MILLISECONDS);
    argument.base_milliseconds =
        refused_key ? KEY_REFUSED_COOLDOWN_MILLISECONDS : RATE_LIMIT_WITHOUT_RESET_MILLISECONDS;
    argument.max_milliseconds = argument.base_milliseconds;
    spisor_status status = accounts->service->report(accounts->service->context, &argument, &answer, &given);
    *cooled = answer.changed == 1;
    return account_store_relayed(accounts, status, &given, refusal);
}

/** Records the cooldown and that the key was seen as it began, which a clock set back later is measured against. */
static spisor_status record(const endpoint_accounts *accounts, const char *store, const endpoint_report *report,
                            spisor_refusal *refusal) {
    int cooled = 0;
    spisor_status status = report_cooldown(accounts, store, report, &cooled, refusal);
    const account_times seen = {&report->now, NULL, NULL, NULL};
    return status == SPISOR_OK && cooled ? write_account(accounts, store, seen, refusal) : status;
}

static spisor_status report_in(const endpoint_accounts *accounts, const char *store, const endpoint_report *report,
                               double set_at, spisor_refusal *refusal) {
    account_state state;
    spisor_status status = read_state(accounts, store, &state, refusal);
    return status == SPISOR_OK && state.set_at == set_at ? record(accounts, store, report, refusal) : status;
}

spisor_status endpoint_accounts_report(const endpoint_accounts *accounts, const char *id,
                                       const endpoint_report *report, double set_at, spisor_refusal *refusal) {
    char *store = NULL;
    if (report->outcome != FOREBAY_ACCOUNTS_RATE_LIMITED && report->outcome != FOREBAY_ACCOUNTS_ERROR) {
        return SPISOR_OK;
    }
    spisor_status status = store_of(accounts, id, &store, refusal);
    if (status == SPISOR_OK) {
        status = report_in(accounts, store, report, set_at, refusal);
    }
    spisor_memory_release(store);
    return status;
}

/** @implNote Marked later than the mark before it even when the clock went back, so no two keys share one. */
static spisor_status renew_in(const endpoint_accounts *accounts, const char *store, double now,
                              spisor_refusal *refusal) {
    account_state state;
    spisor_status status = read_state(accounts, store, &state, refusal);
    if (status == SPISOR_OK) {
        status = account_store_remove(accounts, store, KEY_ACCOUNT, refusal);
    }
    double set_at = fmax(now, state.set_at + 1);
    const account_times times = {NULL, NULL, &set_at, state.paused ? &state.paused : NULL};
    return status == SPISOR_OK ? write_account(accounts, store, times, refusal) : status;
}

spisor_status endpoint_accounts_renew(const endpoint_accounts *accounts, const char *id, double now,
                                      spisor_refusal *refusal) {
    char *store = NULL;
    spisor_status status = store_of(accounts, id, &store, refusal);
    if (status == SPISOR_OK) {
        status = renew_in(accounts, store, now, refusal);
    }
    spisor_memory_release(store);
    return status;
}

spisor_status endpoint_accounts_pause(const endpoint_accounts *accounts, const char *id, int paused,
                                      spisor_refusal *refusal) {
    const account_times times = {NULL, NULL, NULL, &paused};
    char *store = NULL;
    spisor_status status = store_of(accounts, id, &store, refusal);
    if (status == SPISOR_OK) {
        status = write_account(accounts, store, times, refusal);
    }
    spisor_memory_release(store);
    return status;
}

static spisor_status look_in(const endpoint_accounts *accounts, const char *store, double now,
                             endpoint_standing *standing, spisor_refusal *refusal) {
    account_state state;
    spisor_status status = read_state(accounts, store, &state, refusal);
    int asked_since = state.seen_at > state.cooling_until;
    standing->paused = state.paused;
    standing->refused_status = asked_since ? 0 : state.refused_status;
    standing->limited_until = state.refused_status == 0 && state.cooling_until > now ? state.cooling_until : 0;
    return status;
}

spisor_status endpoint_accounts_look(const endpoint_accounts *accounts, const char *id, double now,
                                     endpoint_standing *standing, spisor_refusal *refusal) {
    char *store = NULL;
    memset(standing, 0, sizeof *standing);
    spisor_status status = store_of(accounts, id, &store, refusal);
    if (status == SPISOR_OK) {
        status = look_in(accounts, store, now, standing, refusal);
    }
    spisor_memory_release(store);
    return status;
}
