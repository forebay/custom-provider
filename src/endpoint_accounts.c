#include "endpoint_accounts.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "account_record.h"
#include "spisor/allocation.h"
#include "text.h"

#define KEY_REFUSED_COOLDOWN_MILLISECONDS 1000
#define OTHERS_ANSWER_COOLDOWN_MILLISECONDS 60000
/** Ten minutes once the accounts service took its jitter off, a quarter where none is given. */
#define NO_CREDIT_COOLDOWN_MILLISECONDS 800000
#define RATE_LIMIT_WITHOUT_RESET_MILLISECONDS 10000
#define MOST_COOLDOWN_MILLISECONDS 86400000.0
#define NO_CREDIT_STATUS 402

static char *store_name(const char *id) {
    return text_joined("endpoint.", id, ".json", NULL);
}

/** The endpoint's store, its folder made, freed by the caller. */
static spisor_status store_of(const endpoint_accounts *accounts, const char *id, char **store,
                              spisor_refusal *refusal) {
    char *name = store_name(id);
    spisor_status status =
        name == NULL ? SPISOR_OUT_OF_MEMORY : account_store_path(accounts, name, store, refusal);
    spisor_memory_release(name);
    return status;
}

/** @implNote The name is no store's, since the accounts service locks a store by a file named after it. */
static spisor_status take_lock(const endpoint_accounts *accounts, const char *kind, const char *id, const lock_waiter *waiter,
                               patient_lock **lock, spisor_refusal *refusal) {
    char *path = NULL;
    char *name = text_joined(kind, id, ".lock", NULL);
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

spisor_status endpoint_accounts_lock(const endpoint_accounts *accounts, const char *id, const lock_waiter *waiter,
                                     patient_lock **lock, spisor_refusal *refusal) {
    return take_lock(accounts, "guard.", id, waiter, lock, refusal);
}

spisor_status endpoint_actions_lock(const endpoint_accounts *accounts, const char *id, const lock_waiter *waiter,
                                    patient_lock **lock, spisor_refusal *refusal) {
    return take_lock(accounts, "action.", id, waiter, lock, refusal);
}

/** Acquires the account into the claim, `*known` 0 when the store does not hold it. */
static spisor_status acquire(const endpoint_accounts *accounts, const char *store, const char *account, double now,
                             endpoint_claim *claim, int *known, spisor_refusal *refusal) {
    forebay_accounts_acquire_argument argument = SPISOR_INIT(forebay_accounts_acquire_argument);
    forebay_accounts_acquire_answer answer = SPISOR_INIT(forebay_accounts_acquire_answer);
    spisor_refusal given = SPISOR_INIT(spisor_refusal);
    argument.store = store;
    argument.id = account;
    argument.now = now;
    spisor_status status = accounts->service->acquire(accounts->service->context, &argument, &answer, &given);
    claim->available = answer.kind == FOREBAY_ACCOUNTS_CLAIMED && answer.available == 1;
    claim->knows_available_at = answer.knows_available_at == 1;
    claim->available_at = answer.available_at;
    *known = claim->available || claim->knows_available_at;
    accounts->service->release_acquire_answer(accounts->service->context, &answer);
    return account_store_relayed(accounts, status, &given, refusal);
}

/**
 * Whether an account the store does not hold was lost with it, and not removed.
 *
 * @implNote The first counts as lost whatever the notes say, since its key serves although they were lost too.
 */
static spisor_status was_lost(const endpoint_accounts *accounts, const char *id, const char *account, int *lost,
                              spisor_refusal *refusal) {
    noted_accounts noted;
    spisor_status status = account_notes_read(accounts, id, &noted, refusal);
    *lost = strcmp(account, ENDPOINT_FIRST_ACCOUNT) == 0 || noted_accounts_hold(&noted, account);
    noted_accounts_free(&noted);
    return status;
}

static spisor_status acquire_or_add(const endpoint_accounts *accounts, const char *id, const char *store, const char *account,
                                    double now, endpoint_claim *claim, spisor_refusal *refusal) {
    int known = 0;
    int lost = 0;
    spisor_status status = acquire(accounts, store, account, now, claim, &known, refusal);
    if (status == SPISOR_OK && !known) {
        status = was_lost(accounts, id, account, &lost, refusal);
    }
    if (status == SPISOR_OK && lost) {
        const account_changes none = {0};
        status = account_record_write(accounts, store, account, &none, refusal);
        if (status == SPISOR_OK) {
            status = acquire(accounts, store, account, now, claim, &known, refusal);
        }
    }
    return status;
}

/** Reads the account, all zero but the count when the store does not hold it. */
static spisor_status read_state(const endpoint_accounts *accounts, const char *store, const char *account,
                                account_state *state, size_t *count, spisor_refusal *refusal) {
    forebay_accounts_list_answer listed;
    memset(state, 0, sizeof *state);
    spisor_status status = account_records_list(accounts, store, &listed, refusal);
    for (size_t index = 0; status == SPISOR_OK && index < listed.count; index++) {
        const char *id = account_record_id(&listed.accounts[index]);
        if (id != NULL && strcmp(id, account) == 0) {
            *state = account_record_state(&listed.accounts[index]);
        }
    }
    *count = listed.count;
    account_records_release(accounts, &listed);
    return status;
}

/**
 * Claims an account that cools: a clock that went back since it was last seen moves the cooldown's end back with it,
 * so what was left of it then is left now, and one that had ended by then stays ended.
 *
 * @implNote What passed between that last sight and the change of the clock cannot be known, so it is waited again.
 */
static spisor_status claim_cooling(const endpoint_accounts *accounts, const char *store, const char *account, double now,
                                   const account_state *state, endpoint_claim *claim, spisor_refusal *refusal) {
    account_changes changes = {0};
    changes.seen_at = &now;
    claim->refused_status = state->refused_status;
    if (now < state->seen_at) {
        claim->available_at = account_state_cools_until(state, now);
        claim->available = claim->available_at <= now;
        changes.cooling_until = &claim->available_at;
    }
    return account_record_write(accounts, store, account, &changes, refusal);
}

static spisor_status claim_in(const endpoint_accounts *accounts, const char *id, const char *store, const char *account,
                              double now, endpoint_claim *claim, spisor_refusal *refusal) {
    account_state state;
    size_t count = 0;
    spisor_status status = acquire_or_add(accounts, id, store, account, now, claim, refusal);
    if (status == SPISOR_OK) {
        status = read_state(accounts, store, account, &state, &count, refusal);
        claim->set_at = state.set_at;
    }
    return status == SPISOR_OK && !claim->available && claim->knows_available_at
               ? claim_cooling(accounts, store, account, now, &state, claim, refusal)
               : status;
}

spisor_status endpoint_accounts_claim(const endpoint_accounts *accounts, const char *id, const char *account, double now,
                                      endpoint_claim *claim, spisor_refusal *refusal) {
    char *store = NULL;
    memset(claim, 0, sizeof *claim);
    spisor_status status = store_of(accounts, id, &store, refusal);
    if (status == SPISOR_OK) {
        status = claim_in(accounts, id, store, account, now, claim, refusal);
    }
    spisor_memory_release(store);
    return status;
}

/** How long an account rests when the upstream names no time for it, before the accounts service's jitter. */
static double base_cooldown(const endpoint_report *report, size_t account_count) {
    if (report->outcome == FOREBAY_ACCOUNTS_RATE_LIMITED) {
        return RATE_LIMIT_WITHOUT_RESET_MILLISECONDS;
    }
    if (report->status == NO_CREDIT_STATUS) {
        return NO_CREDIT_COOLDOWN_MILLISECONDS;
    }
    return account_count > 1 ? OTHERS_ANSWER_COOLDOWN_MILLISECONDS : KEY_REFUSED_COOLDOWN_MILLISECONDS;
}

/** Reports to the accounts service, `*cooled` 1 when that set the cooldown. */
static spisor_status report_cooldown(const endpoint_accounts *accounts, const char *store, const char *account,
                                     const endpoint_report *report, double base, int *cooled, spisor_refusal *refusal) {
    forebay_accounts_report_argument argument = SPISOR_INIT(forebay_accounts_report_argument);
    forebay_accounts_report_answer answer = SPISOR_INIT(forebay_accounts_report_answer);
    spisor_refusal given = SPISOR_INIT(spisor_refusal);
    argument.store = store;
    argument.id = account;
    argument.outcome = report->outcome;
    argument.now = report->now;
    argument.reason = report->outcome == FOREBAY_ACCOUNTS_ERROR ? account_refusal_reason(report->status) : NULL;
    argument.has_reset_at = (uint32_t)report->has_reset_at;
    argument.reset_at = fmin(report->reset_at, report->now + MOST_COOLDOWN_MILLISECONDS);
    argument.base_milliseconds = base;
    argument.max_milliseconds = base;
    spisor_status status = accounts->service->report(accounts->service->context, &argument, &answer, &given);
    *cooled = answer.changed == 1;
    return account_store_relayed(accounts, status, &given, refusal);
}

/** Records the cooldown and that the account was seen as it began, which a clock set back later is measured against. */
static spisor_status record(const endpoint_accounts *accounts, const char *store, const char *account,
                            const endpoint_report *report, double base, spisor_refusal *refusal) {
    int cooled = 0;
    account_changes seen = {0};
    seen.seen_at = &report->now;
    spisor_status status = report_cooldown(accounts, store, account, report, base, &cooled, refusal);
    return status == SPISOR_OK && cooled ? account_record_write(accounts, store, account, &seen, refusal) : status;
}

static spisor_status report_in(const endpoint_accounts *accounts, const char *store, const char *account,
                               const endpoint_report *report, double set_at, spisor_refusal *refusal) {
    account_state state;
    size_t count = 0;
    spisor_status status = read_state(accounts, store, account, &state, &count, refusal);
    return status == SPISOR_OK && state.set_at == set_at
               ? record(accounts, store, account, report, base_cooldown(report, count), refusal)
               : status;
}

spisor_status endpoint_accounts_report(const endpoint_accounts *accounts, const char *id, const char *account,
                                       const endpoint_report *report, double set_at, spisor_refusal *refusal) {
    char *store = NULL;
    if (report->outcome != FOREBAY_ACCOUNTS_RATE_LIMITED && report->outcome != FOREBAY_ACCOUNTS_ERROR) {
        return SPISOR_OK;
    }
    spisor_status status = store_of(accounts, id, &store, refusal);
    if (status == SPISOR_OK) {
        status = report_in(accounts, store, account, report, set_at, refusal);
    }
    spisor_memory_release(store);
    return status;
}

/** @implNote Marked later than the mark before it even when the clock went back, so no two keys share one. */
static spisor_status renew_in(const endpoint_accounts *accounts, const char *store, const char *account, double now,
                              spisor_refusal *refusal) {
    static const double NEVER = 0;
    account_state state;
    size_t count = 0;
    spisor_status status = read_state(accounts, store, account, &state, &count, refusal);
    double set_at = fmax(now, state.set_at + 1);
    account_changes changes = {0};
    changes.seen_at = &NEVER;
    changes.cooling_until = &NEVER;
    changes.set_at = &set_at;
    changes.reason = "";
    return status == SPISOR_OK ? account_record_write(accounts, store, account, &changes, refusal) : status;
}

spisor_status endpoint_accounts_renew(const endpoint_accounts *accounts, const char *id, const char *account, double now,
                                      spisor_refusal *refusal) {
    char *store = NULL;
    spisor_status status = store_of(accounts, id, &store, refusal);
    if (status == SPISOR_OK) {
        status = renew_in(accounts, store, account, now, refusal);
    }
    spisor_memory_release(store);
    return status;
}

/** Fills the empty `account` from its record; 0 out of memory. */
static int read_account(const spisor_value *record_read, double now, endpoint_account *account) {
    const account_state state = account_record_state(record_read);
    const char *name = account_record_name(record_read);
    double until = account_state_cools_until(&state, now);
    snprintf(account->id, sizeof account->id, "%s", account_record_id(record_read));
    account->refused_status = state.seen_at > state.cooling_until ? 0 : state.refused_status;
    account->resting_until = until > now ? until : 0;
    account->is_limited = account->resting_until != 0 && state.refused_status == 0;
    account->is_stored = 1;
    account->rank = state.rank;
    account->name = name == NULL ? NULL : spisor_memory_duplicate_text(name);
    return name == NULL || account->name != NULL;
}

/** Moves the account at the end to its place, behind those of its own rank. */
static void put_in_place(endpoint_account_list *list) {
    size_t place = list->count - 1;
    const endpoint_account added = list->items[place];
    for (; place > 0 && list->items[place - 1].rank > added.rank; place--) {
        list->items[place] = list->items[place - 1];
    }
    list->items[place] = added;
}

/** Lists an account the store does not hold, unless it does. */
static void add_unstored(endpoint_account_list *list, const char *account) {
    if (endpoint_accounts_find(list, account) == NULL) {
        snprintf(list->items[list->count++].id, ENDPOINT_ACCOUNT_BYTES, "%s", account);
        put_in_place(list);
    }
}

/** Fills the list, which has room for them, from the store's records, the notes and the first account; 0 out of memory. */
static int read_accounts(const forebay_accounts_list_answer *listed, const noted_accounts *noted, double now,
                         endpoint_account_list *list) {
    for (size_t index = 0; index < listed->count; index++) {
        if (is_account_id(account_record_id(&listed->accounts[index]))) {
            if (!read_account(&listed->accounts[index], now, &list->items[list->count++])) {
                return 0;
            }
            put_in_place(list);
        }
    }
    add_unstored(list, ENDPOINT_FIRST_ACCOUNT);
    for (size_t index = 0; index < noted->count; index++) {
        add_unstored(list, noted->ids[index]);
    }
    return 1;
}

static spisor_status list_in(const endpoint_accounts *accounts, const char *id, const char *store, double now,
                             endpoint_account_list *list, spisor_refusal *refusal) {
    forebay_accounts_list_answer listed;
    noted_accounts noted = {NULL, 0};
    spisor_status status = account_records_list(accounts, store, &listed, refusal);
    if (status == SPISOR_OK) {
        status = account_notes_read(accounts, id, &noted, refusal);
    }
    if (status == SPISOR_OK) {
        list->items = spisor_memory_allocate_zeroed(listed.count + noted.count + 1, sizeof *list->items);
        if (list->items == NULL || !read_accounts(&listed, &noted, now, list)) {
            endpoint_accounts_free(list);
            status = SPISOR_OUT_OF_MEMORY;
        }
    }
    noted_accounts_free(&noted);
    account_records_release(accounts, &listed);
    return status;
}

spisor_status endpoint_accounts_list(const endpoint_accounts *accounts, const char *id, double now,
                                     endpoint_account_list *list, spisor_refusal *refusal) {
    char *name = store_name(id);
    char *store = name == NULL ? NULL : account_store_named(accounts, name);
    memset(list, 0, sizeof *list);
    spisor_status status = store == NULL ? SPISOR_OUT_OF_MEMORY : list_in(accounts, id, store, now, list, refusal);
    spisor_memory_release(store);
    spisor_memory_release(name);
    return status;
}

void endpoint_accounts_free(endpoint_account_list *list) {
    for (size_t index = 0; index < list->count; index++) {
        spisor_memory_release(list->items[index].name);
    }
    spisor_memory_release(list->items);
    memset(list, 0, sizeof *list);
}

const endpoint_account *endpoint_accounts_find(const endpoint_account_list *list, const char *account) {
    for (size_t index = 0; index < list->count; index++) {
        if (strcmp(list->items[index].id, account) == 0) {
            return &list->items[index];
        }
    }
    return NULL;
}

/** The number after the highest one, so an id is not given again while an account behind it is left. */
static unsigned long next_number(const endpoint_account_list *list) {
    unsigned long highest = 0;
    for (size_t index = 0; index < list->count; index++) {
        unsigned long number = 0;
        for (const char *digit = list->items[index].id; *digit != '\0'; digit++) {
            number = number * 10 + (unsigned long)(*digit - '0');
        }
        highest = number > highest ? number : highest;
    }
    return highest + 1;
}

/** What a change of the endpoint's accounts is told: the account it is about, empty for a new one. */
typedef struct list_change {
    char *account;
    const char *name;
    int is_new;
} list_change;

static spisor_status change_in(const endpoint_accounts *accounts, const char *store, const endpoint_account_list *list,
                               double now, const list_change *change, spisor_refusal *refusal) {
    double rank = change->is_new ? list->items[list->count - 1].rank + 1 : list->items[0].rank - 1;
    account_changes changes = {0};
    changes.rank = &rank;
    if (change->is_new && change->account[0] == '\0') {
        snprintf(change->account, ENDPOINT_ACCOUNT_BYTES, "%lu", next_number(list));
    }
    if (change->is_new) {
        changes.set_at = &now;
        changes.name = change->name == NULL ? "" : change->name;
    }
    return account_record_write(accounts, store, change->account, &changes, refusal);
}

static spisor_status change_list(const endpoint_accounts *accounts, const char *id, double now, const list_change *change,
                                 spisor_refusal *refusal) {
    char *store = NULL;
    endpoint_account_list list = {NULL, 0};
    spisor_status status = store_of(accounts, id, &store, refusal);
    if (status == SPISOR_OK) {
        status = list_in(accounts, id, store, now, &list, refusal);
    }
    if (status == SPISOR_OK) {
        status = change_in(accounts, store, &list, now, change, refusal);
    }
    endpoint_accounts_free(&list);
    spisor_memory_release(store);
    return status;
}

spisor_status endpoint_accounts_add(const endpoint_accounts *accounts, const char *id, const char *name, int is_first_free,
                                    double now, char account[ENDPOINT_ACCOUNT_BYTES], spisor_refusal *refusal) {
    const list_change added = {account, name, 1};
    snprintf(account, ENDPOINT_ACCOUNT_BYTES, "%s", is_first_free ? ENDPOINT_FIRST_ACCOUNT : "");
    return change_list(accounts, id, now, &added, refusal);
}

spisor_status endpoint_accounts_put_first(const endpoint_accounts *accounts, const char *id, const char *account, double now,
                                          spisor_refusal *refusal) {
    char moved[ENDPOINT_ACCOUNT_BYTES];
    const list_change change = {moved, NULL, 0};
    snprintf(moved, sizeof moved, "%s", account);
    return change_list(accounts, id, now, &change, refusal);
}

spisor_status endpoint_accounts_remove(const endpoint_accounts *accounts, const char *id, const char *account,
                                       spisor_refusal *refusal) {
    char *store = NULL;
    spisor_status status = store_of(accounts, id, &store, refusal);
    if (status == SPISOR_OK) {
        status = account_store_remove(accounts, store, account, refusal);
    }
    spisor_memory_release(store);
    return status;
}
