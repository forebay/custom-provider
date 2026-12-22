#include "endpoint_accounts.h"

#include <string.h>

#include "relay.h"
#include "spisor/allocation.h"
#include "spisor/file.h"
#include "text.h"

#define KEY_ACCOUNT "key"
#define KEY_REFUSED_COOLDOWN_MILLISECONDS 1000
#define RATE_LIMIT_WITHOUT_RESET_MILLISECONDS 10000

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

static spisor_status add_key_account(const endpoint_accounts *accounts, const char *store, spisor_refusal *refusal) {
    spisor_value id = {SPISOR_VALUE_TEXT, 0, 0, KEY_ACCOUNT, sizeof KEY_ACCOUNT - 1, NULL, NULL, 0};
    spisor_entry members[] = {{"id", 2, id}};
    spisor_value account = {SPISOR_VALUE_RECORD, 0, 0, NULL, 0, NULL, members, 1};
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

static spisor_status claim_in(const endpoint_accounts *accounts, const char *store, double now, endpoint_claim *claim,
                              spisor_refusal *refusal) {
    int known = 0;
    spisor_status status = acquire(accounts, store, now, claim, &known, refusal);
    if (status == SPISOR_OK && !known) {
        status = add_key_account(accounts, store, refusal);
        if (status == SPISOR_OK) {
            status = acquire(accounts, store, now, claim, &known, refusal);
        }
    }
    return status;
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

static spisor_status report_in(const endpoint_accounts *accounts, const char *store, const endpoint_report *report,
                               spisor_refusal *refusal) {
    forebay_accounts_report_argument argument = SPISOR_INIT(forebay_accounts_report_argument);
    forebay_accounts_report_answer answer = SPISOR_INIT(forebay_accounts_report_answer);
    spisor_refusal given = SPISOR_INIT(spisor_refusal);
    int refused_key = report->outcome == FOREBAY_ACCOUNTS_ERROR;
    argument.store = store;
    argument.id = KEY_ACCOUNT;
    argument.outcome = report->outcome;
    argument.now = report->now;
    argument.reason = refused_key ? "key refused" : NULL;
    argument.has_reset_at = (uint32_t)report->has_reset_at;
    argument.reset_at = report->reset_at;
    argument.base_milliseconds =
        refused_key ? KEY_REFUSED_COOLDOWN_MILLISECONDS : RATE_LIMIT_WITHOUT_RESET_MILLISECONDS;
    argument.max_milliseconds = argument.base_milliseconds;
    spisor_status status = accounts->service->report(accounts->service->context, &argument, &answer, &given);
    return relayed(accounts, status, &given, refusal);
}

spisor_status endpoint_accounts_report(const endpoint_accounts *accounts, const char *id,
                                       const endpoint_report *report, spisor_refusal *refusal) {
    char *store = NULL;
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
