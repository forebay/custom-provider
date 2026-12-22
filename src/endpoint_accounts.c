#include "endpoint_accounts.h"

#include <math.h>
#include <string.h>

#include "relay.h"
#include "spisor/allocation.h"
#include "spisor/file.h"
#include "text.h"

#define KEY_ACCOUNT "key"
/** Members of the account the accounts service reads and writes too: it sets the first at every claim it grants. */
#define SEEN_MEMBER "lastUsed"
#define COOLING_MEMBER "coolingDownUntil"
#define REASON_MEMBER "cooldownReason"
#define KEY_REFUSED_COOLDOWN_MILLISECONDS 1000
#define RATE_LIMIT_WITHOUT_RESET_MILLISECONDS 10000

/** The reason a refused key cools for, which keeps the status it was refused with. */
typedef struct key_refusal {
    uint32_t status;
    const char *reason;
} key_refusal;

static const key_refusal KEY_REFUSALS[] = {{401, "key refused with 401"}, {403, "key refused with 403"}};

/** The endpoint's store, its folder made, freed by the caller. */
static spisor_status store_of(const endpoint_accounts *accounts, const char *id, char **store,
                              spisor_refusal *refusal) {
    spisor_status made = spisor_make_directories(accounts->folder);
    if (made != SPISOR_OK) {
        return made == SPISOR_OUT_OF_MEMORY
                   ? made
                   : spisor_refuse(refusal, "the plugin's folder for its accounts cannot be made", NULL);
    }
    *store = text_joined(accounts->folder, "/endpoint.", id, ".json", NULL);
    return *store == NULL ? SPISOR_OUT_OF_MEMORY : SPISOR_OK;
}

static spisor_status relayed(const endpoint_accounts *accounts, spisor_status status, spisor_refusal *given,
                             spisor_refusal *refusal) {
    return relay_refusal(status, given, accounts->service->release_refusal, accounts->service->context, refusal);
}

static spisor_entry time_entry(const char *key, double time) {
    spisor_value value = {SPISOR_VALUE_NUMBER, 0, time, NULL, 0, NULL, NULL, 0};
    spisor_entry entry = {key, strlen(key), value};
    return entry;
}

/** Lays the times that are not NULL over the key's account, adding it when the store has none. */
static spisor_status write_account(const endpoint_accounts *accounts, const char *store, const double *seen_at,
                                   const double *cooling_until, spisor_refusal *refusal) {
    spisor_value id = {SPISOR_VALUE_TEXT, 0, 0, KEY_ACCOUNT, sizeof KEY_ACCOUNT - 1, NULL, NULL, 0};
    spisor_entry members[3] = {{"id", 2, id}};
    spisor_value account = {SPISOR_VALUE_RECORD, 0, 0, NULL, 0, NULL, members, 1};
    if (seen_at != NULL) {
        members[account.count++] = time_entry(SEEN_MEMBER, *seen_at);
    }
    if (cooling_until != NULL) {
        members[account.count++] = time_entry(COOLING_MEMBER, *cooling_until);
    }
    forebay_accounts_upsert_argument argument = SPISOR_INIT(forebay_accounts_upsert_argument);
    forebay_accounts_upsert_answer answer = SPISOR_INIT(forebay_accounts_upsert_answer);
    spisor_refusal given = SPISOR_INIT(spisor_refusal);
    argument.store = store;
    argument.account = &account;
    spisor_status status = accounts->service->upsert(accounts->service->context, &argument, &answer, &given);
    return relayed(accounts, status, &given, refusal);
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
    return relayed(accounts, status, &given, refusal);
}

static spisor_status acquire_or_add(const endpoint_accounts *accounts, const char *store, double now,
                                    endpoint_claim *claim, spisor_refusal *refusal) {
    int known = 0;
    spisor_status status = acquire(accounts, store, now, claim, &known, refusal);
    if (status == SPISOR_OK && !known) {
        status = write_account(accounts, store, NULL, NULL, refusal);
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

/** Reads the running cooldown: when the key was last seen by the clock, and what the key was refused with. */
static spisor_status read_cooldown(const endpoint_accounts *accounts, const char *store, double *seen_at,
                                   uint32_t *refused_status, spisor_refusal *refusal) {
    forebay_accounts_list_argument argument = SPISOR_INIT(forebay_accounts_list_argument);
    forebay_accounts_list_answer answer = SPISOR_INIT(forebay_accounts_list_answer);
    spisor_refusal given = SPISOR_INIT(spisor_refusal);
    argument.store = store;
    spisor_status status = accounts->service->list(accounts->service->context, &argument, &answer, &given);
    if (status == SPISOR_OK && answer.count > 0) {
        *seen_at = number_member(&answer.accounts[0], SEEN_MEMBER);
        *refused_status = refused_status_of(&answer.accounts[0]);
    }
    accounts->service->release_list_answer(accounts->service->context, &answer);
    return relayed(accounts, status, &given, refusal);
}

/**
 * Claims a key that cools: a clock that went back since the key was last seen moves the cooldown's end back with it,
 * so what was left of it then is left now, and one that had ended by then stays ended.
 *
 * @implNote What passed between that last sight and the change of the clock cannot be known, so it is waited again.
 */
static spisor_status claim_cooling(const endpoint_accounts *accounts, const char *store, double now,
                                   endpoint_claim *claim, spisor_refusal *refusal) {
    double seen_at = now;
    spisor_status status = read_cooldown(accounts, store, &seen_at, &claim->refused_status, refusal);
    if (status != SPISOR_OK) {
        return status;
    }
    if (now < seen_at) {
        claim->available_at = fmax(claim->available_at - seen_at, 0) + now;
        claim->available = claim->available_at <= now;
    }
    return write_account(accounts, store, &now, &claim->available_at, refusal);
}

static spisor_status claim_in(const endpoint_accounts *accounts, const char *store, double now, endpoint_claim *claim,
                              spisor_refusal *refusal) {
    spisor_status status = acquire_or_add(accounts, store, now, claim, refusal);
    return status == SPISOR_OK && !claim->available && claim->knows_available_at
               ? claim_cooling(accounts, store, now, claim, refusal)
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
    argument.reset_at = report->reset_at;
    argument.base_milliseconds =
        refused_key ? KEY_REFUSED_COOLDOWN_MILLISECONDS : RATE_LIMIT_WITHOUT_RESET_MILLISECONDS;
    argument.max_milliseconds = argument.base_milliseconds;
    spisor_status status = accounts->service->report(accounts->service->context, &argument, &answer, &given);
    *cooled = answer.changed == 1;
    return relayed(accounts, status, &given, refusal);
}

/** Records the cooldown and that the key was seen as it began, which a clock set back later is measured against. */
static spisor_status report_in(const endpoint_accounts *accounts, const char *store, const endpoint_report *report,
                               spisor_refusal *refusal) {
    int cooled = 0;
    spisor_status status = report_cooldown(accounts, store, report, &cooled, refusal);
    return status == SPISOR_OK && cooled ? write_account(accounts, store, &report->now, NULL, refusal) : status;
}

spisor_status endpoint_accounts_report(const endpoint_accounts *accounts, const char *id,
                                       const endpoint_report *report, spisor_refusal *refusal) {
    char *store = NULL;
    if (report->outcome != FOREBAY_ACCOUNTS_RATE_LIMITED && report->outcome != FOREBAY_ACCOUNTS_ERROR) {
        return SPISOR_OK;
    }
    spisor_status status = store_of(accounts, id, &store, refusal);
    if (status == SPISOR_OK) {
        status = report_in(accounts, store, report, refusal);
    }
    spisor_memory_release(store);
    return status;
}

static spisor_status remove_in(const endpoint_accounts *accounts, const char *store, spisor_refusal *refusal) {
    forebay_accounts_remove_argument argument = SPISOR_INIT(forebay_accounts_remove_argument);
    forebay_accounts_remove_answer answer = SPISOR_INIT(forebay_accounts_remove_answer);
    spisor_refusal given = SPISOR_INIT(spisor_refusal);
    argument.store = store;
    argument.id = KEY_ACCOUNT;
    spisor_status status = accounts->service->remove(accounts->service->context, &argument, &answer, &given);
    return relayed(accounts, status, &given, refusal);
}

spisor_status endpoint_accounts_forget(const endpoint_accounts *accounts, const char *id, spisor_refusal *refusal) {
    char *store = NULL;
    spisor_status status = store_of(accounts, id, &store, refusal);
    if (status == SPISOR_OK) {
        status = remove_in(accounts, store, refusal);
    }
    spisor_memory_release(store);
    return status;
}
