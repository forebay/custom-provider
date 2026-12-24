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
#define REFUSED_MODEL_MILLISECONDS 600000.0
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
static spisor_status take_lock(const endpoint_accounts *accounts, const char *kind, const char *held_by, const char *id,
                               const lock_waiter *waiter, patient_lock **lock, spisor_refusal *refusal) {
    char *path = NULL;
    char *name = text_joined(kind, id, ".lock", NULL);
    spisor_status status = name == NULL ? SPISOR_OUT_OF_MEMORY : account_store_path(accounts, name, &path, refusal);
    if (status == SPISOR_OK) {
        status = patient_lock_take(path, waiter, lock);
        if (status == SPISOR_NONE) {
            status = spisor_refuse(refusal, held_by, "close the other one, or wait until it is done, and try again");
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
    return take_lock(accounts, "guard.", "the call ended while another held the lock of the endpoint's accounts", id, waiter, lock, refusal);
}

spisor_status endpoint_actions_lock(const endpoint_accounts *accounts, const char *id, const lock_waiter *waiter,
                                    patient_lock **lock, spisor_refusal *refusal) {
    return take_lock(accounts, "action.", "another action on this endpoint is still open", id, waiter, lock, refusal);
}

/** One account's claim or report: the endpoint, its store, the account and the model it is for. */
typedef struct asked_account {
    const endpoint_accounts *accounts;
    const char *endpoint;
    const char *store;
    const char *account;
    const char *model;
} asked_account;

/** Acquires the account into the claim, `*known` 0 when the store does not hold it. */
static spisor_status acquire(const asked_account *asked, double now, endpoint_claim *claim, int *known, spisor_refusal *refusal) {
    const endpoint_accounts *accounts = asked->accounts;
    forebay_accounts_acquire_argument argument = SPISOR_INIT(forebay_accounts_acquire_argument);
    forebay_accounts_acquire_answer answer = SPISOR_INIT(forebay_accounts_acquire_answer);
    spisor_refusal given = SPISOR_INIT(spisor_refusal);
    argument.store = asked->store;
    argument.id = asked->account;
    argument.lane = asked->model;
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
static spisor_status was_lost(const asked_account *asked, int *lost, spisor_refusal *refusal) {
    noted_accounts noted;
    spisor_status status = account_notes_read(asked->accounts, asked->endpoint, &noted, refusal);
    *lost = strcmp(asked->account, ENDPOINT_FIRST_ACCOUNT) == 0 || noted_accounts_hold(&noted, asked->account);
    noted_accounts_free(&noted);
    return status;
}

static spisor_status acquire_or_add(const asked_account *asked, double now, endpoint_claim *claim, spisor_refusal *refusal) {
    int known = 0;
    int lost = 0;
    spisor_status status = acquire(asked, now, claim, &known, refusal);
    if (status == SPISOR_OK && !known) {
        status = was_lost(asked, &lost, refusal);
    }
    if (status == SPISOR_OK && lost) {
        const account_changes none = {0};
        status = account_record_write(asked->accounts, asked->store, asked->account, &none, refusal);
        if (status == SPISOR_OK) {
            status = acquire(asked, now, claim, &known, refusal);
        }
    }
    return status;
}

/** How far the clock went back since the account was last seen, 0 when it did not. */
static double went_back(const account_state *state, double now) {
    return fmax(state->seen_at - now, 0);
}

/**
 * Reads the account and the models it rests for on a clock that says `now`, all empty but the count when the store does not
 * hold it; `rests` is freed by the caller whatever is answered.
 */
static spisor_status read_state(const asked_account *asked, double now, account_state *state, model_rests *rests, size_t *count,
                                spisor_refusal *refusal) {
    forebay_accounts_list_answer listed;
    memset(state, 0, sizeof *state);
    memset(rests, 0, sizeof *rests);
    spisor_status status = account_records_list(asked->accounts, asked->store, &listed, refusal);
    for (size_t index = 0; status == SPISOR_OK && index < listed.count; index++) {
        const char *id = account_record_id(&listed.accounts[index]);
        if (id != NULL && strcmp(id, asked->account) == 0) {
            *state = account_record_state(&listed.accounts[index]);
            model_rests_free(rests);
            status = model_rests_read(&listed.accounts[index], now, went_back(state, now), rests) ? SPISOR_OK
                                                                                                  : SPISOR_OUT_OF_MEMORY;
        }
    }
    *count = listed.count;
    account_records_release(asked->accounts, &listed);
    return status;
}

/** Writes what the account keeps of its times as a clock that went back to `now` would have seen them. */
static spisor_status write_moved(const asked_account *asked, double now, const account_state *state, const model_rests *rests,
                                 spisor_refusal *refusal) {
    account_changes changes = {0};
    spisor_entry *entries = NULL;
    spisor_value moved;
    double asked_at = state->asked_at - went_back(state, now);
    double until = account_state_cools_until(state, now);
    spisor_status status = SPISOR_OUT_OF_MEMORY;
    changes.seen_at = &now;
    changes.asked_at = &asked_at;
    changes.cooling_until = &until;
    changes.model_rests = &moved;
    if (model_rests_value(rests, &entries, &moved)) {
        status = account_record_write(asked->accounts, asked->store, asked->account, &changes, refusal);
    }
    model_rests_free_entries(entries, rests->count);
    return status;
}

/**
 * Moves the account's times back with a clock that went back since it was last seen, so what was left of each rest then is
 * left now, and one that had ended by then stays ended.
 *
 * @implNote What passed between that last sight and the change of the clock cannot be known, so it is waited again.
 */
static spisor_status follow_clock(const asked_account *asked, double now, account_state *state, spisor_refusal *refusal) {
    model_rests rests;
    size_t count = 0;
    spisor_status status = read_state(asked, now, state, &rests, &count, refusal);
    if (status == SPISOR_OK && went_back(state, now) > 0) {
        status = write_moved(asked, now, state, &rests, refusal);
        state->cooling_until = account_state_cools_until(state, now);
    }
    model_rests_free(&rests);
    return status;
}

static spisor_status claim_in(const asked_account *asked, double now, endpoint_claim *claim, spisor_refusal *refusal) {
    account_state state;
    account_changes seen = {0};
    seen.seen_at = &now;
    spisor_status status = follow_clock(asked, now, &state, refusal);
    if (status == SPISOR_OK) {
        status = acquire_or_add(asked, now, claim, refusal);
        claim->set_at = state.set_at;
    }
    if (status != SPISOR_OK || claim->available || !claim->knows_available_at) {
        return status;
    }
    claim->refused_status = state.cooling_until >= claim->available_at ? state.refused_status : 0;
    return account_record_write(asked->accounts, asked->store, asked->account, &seen, refusal);
}

spisor_status endpoint_accounts_claim(const endpoint_accounts *accounts, const char *id, const char *account, const char *model,
                                      double now, endpoint_claim *claim, spisor_refusal *refusal) {
    char *store = NULL;
    memset(claim, 0, sizeof *claim);
    spisor_status status = store_of(accounts, id, &store, refusal);
    if (status == SPISOR_OK) {
        const asked_account asked = {accounts, id, store, account, model};
        status = claim_in(&asked, now, claim, refusal);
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

/** Reports to the accounts service, for `lane` alone unless it is NULL, `*rested` 1 when that had the account rest. */
static spisor_status report_rest(const asked_account *asked, const endpoint_report *report, const char *lane, double base,
                                 int *rested, spisor_refusal *refusal) {
    const endpoint_accounts *accounts = asked->accounts;
    forebay_accounts_report_argument argument = SPISOR_INIT(forebay_accounts_report_argument);
    forebay_accounts_report_answer answer = SPISOR_INIT(forebay_accounts_report_answer);
    spisor_refusal given = SPISOR_INIT(spisor_refusal);
    argument.store = asked->store;
    argument.id = asked->account;
    argument.lane = lane;
    argument.outcome = report->is_model_refused ? FOREBAY_ACCOUNTS_RATE_LIMITED : report->outcome;
    argument.now = report->now;
    argument.reason = report->outcome == FOREBAY_ACCOUNTS_ERROR ? account_refusal_reason(report->status) : NULL;
    argument.has_reset_at = report->is_model_refused || report->has_reset_at ? 1u : 0u;
    argument.reset_at = report->is_model_refused
                            ? report->now + REFUSED_MODEL_MILLISECONDS
                            : fmin(report->reset_at, report->now + MOST_COOLDOWN_MILLISECONDS);
    argument.base_milliseconds = base;
    argument.max_milliseconds = base;
    spisor_status status = accounts->service->report(accounts->service->context, &argument, &answer, &given);
    *rested = answer.changed == 1;
    return account_store_relayed(accounts, status, &given, refusal);
}

/** Whether the model's rest already runs as long, as another request may have heard of the limit later than this one. */
static int is_covered(const endpoint_report *report, const model_rests *rests) {
    double running = model_rests_until(rests, report->model, report->is_model_refused);
    return running > 0 && (!report->has_reset_at || report->reset_at <= running);
}

/** Records the rest and that the account was seen as it began, which a clock set back later is measured against. */
static spisor_status record(const asked_account *asked, const endpoint_report *report, const char *lane, double base,
                            spisor_refusal *refusal) {
    int rested = 0;
    account_changes seen = {0};
    seen.seen_at = &report->now;
    spisor_status status = report_rest(asked, report, lane, base, &rested, refusal);
    return status == SPISOR_OK && rested ? account_record_write(asked->accounts, asked->store, asked->account, &seen, refusal)
                                         : status;
}

static int is_of_model(const endpoint_report *report) {
    return report->is_model_refused || (report->outcome == FOREBAY_ACCOUNTS_RATE_LIMITED && !report->is_account_limited);
}

static spisor_status record_for_model(const asked_account *asked, const endpoint_report *report, const model_rests *rests,
                                      size_t account_count, spisor_refusal *refusal) {
    if (is_covered(report, rests) || (report->is_model_refused && account_count < 2)) {
        return SPISOR_OK;
    }
    char *lane = model_rest_lane(report->model, report->is_model_refused);
    spisor_status status =
        lane == NULL ? SPISOR_OUT_OF_MEMORY : record(asked, report, lane, base_cooldown(report, account_count), refusal);
    spisor_memory_release(lane);
    return status;
}

static spisor_status report_in(const asked_account *asked, const endpoint_report *report, double set_at,
                               spisor_refusal *refusal) {
    account_state state;
    model_rests rests;
    size_t count = 0;
    spisor_status status = read_state(asked, report->now, &state, &rests, &count, refusal);
    if (status == SPISOR_OK && state.set_at == set_at) {
        status = is_of_model(report) ? record_for_model(asked, report, &rests, count, refusal)
                                     : record(asked, report, NULL, base_cooldown(report, count), refusal);
    }
    model_rests_free(&rests);
    return status;
}

spisor_status endpoint_accounts_report(const endpoint_accounts *accounts, const char *id, const char *account,
                                       const endpoint_report *report, double set_at, spisor_refusal *refusal) {
    char *store = NULL;
    spisor_status status = store_of(accounts, id, &store, refusal);
    if (status == SPISOR_OK) {
        const asked_account asked = {accounts, id, store, account, report->model};
        status = report_in(&asked, report, set_at, refusal);
    }
    spisor_memory_release(store);
    return status;
}

/** @implNote Marked later than the mark before it even when the clock went back, so no two keys share one. */
static spisor_status renew_in(const asked_account *asked, double now, spisor_refusal *refusal) {
    static const double NEVER = 0;
    static const spisor_value NO_RESTS = {SPISOR_VALUE_RECORD, 0, 0, NULL, 0, NULL, NULL, 0};
    account_state state;
    model_rests rests;
    size_t count = 0;
    spisor_status status = read_state(asked, now, &state, &rests, &count, refusal);
    double set_at = fmax(now, state.set_at + 1);
    account_changes changes = {0};
    changes.seen_at = &NEVER;
    changes.asked_at = &NEVER;
    changes.cooling_until = &NEVER;
    changes.model_rests = &NO_RESTS;
    changes.set_at = &set_at;
    changes.reason = "";
    model_rests_free(&rests);
    return status == SPISOR_OK ? account_record_write(asked->accounts, asked->store, asked->account, &changes, refusal) : status;
}

spisor_status endpoint_accounts_renew(const endpoint_accounts *accounts, const char *id, const char *account, double now,
                                      spisor_refusal *refusal) {
    char *store = NULL;
    spisor_status status = store_of(accounts, id, &store, refusal);
    if (status == SPISOR_OK) {
        const asked_account asked = {accounts, id, store, account, NULL};
        status = renew_in(&asked, now, refusal);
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
    account->asked_at = state.asked_at;
    account->name = name == NULL ? NULL : spisor_memory_duplicate_text(name);
    return (name == NULL || account->name != NULL) &&
           model_rests_read(record_read, now, went_back(&state, now), &account->models);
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

spisor_status endpoint_accounts_condition(const endpoint_accounts *accounts, const char *id, store_condition *condition) {
    char *name = store_name(id);
    char *store = name == NULL ? NULL : account_store_named(accounts, name);
    *condition = STORE_WHOLE;
    spisor_status status = store == NULL ? SPISOR_OUT_OF_MEMORY : account_store_condition(store, condition);
    spisor_memory_release(store);
    spisor_memory_release(name);
    return status;
}

spisor_status endpoint_accounts_mend(const endpoint_accounts *accounts, const char *id, spisor_refusal *refusal) {
    char *store = NULL;
    char *notes = account_notes_path(accounts);
    spisor_status status = notes == NULL ? SPISOR_OUT_OF_MEMORY : store_of(accounts, id, &store, refusal);
    if (status == SPISOR_OK) {
        status = account_store_mend(store, refusal);
    }
    if (status == SPISOR_OK) {
        status = account_store_mend(notes, refusal);
    }
    spisor_memory_release(notes);
    spisor_memory_release(store);
    return status;
}

static void look_at_model(endpoint_account *account, const char *model) {
    double limited_until = model_rests_until(&account->models, model, 0);
    if (limited_until > account->resting_until) {
        account->resting_until = limited_until;
        account->is_limited = 1;
    }
}

void endpoint_accounts_look_at_model(endpoint_account_list *list, const char *model) {
    size_t place = 0;
    for (size_t left = list->count; left > 0; left--) {
        endpoint_account account = list->items[place];
        look_at_model(&account, model);
        if (model_rests_until(&account.models, model, 1) == 0) {
            list->items[place++] = account;
            continue;
        }
        memmove(&list->items[place], &list->items[place + 1], (list->count - place - 1) * sizeof account);
        list->items[list->count - 1] = account;
    }
}

void endpoint_accounts_free(endpoint_account_list *list) {
    for (size_t index = 0; index < list->count; index++) {
        model_rests_free(&list->items[index].models);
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
