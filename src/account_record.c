#include "account_record.h"

#include <math.h>
#include <string.h>

#include "model_rests.h"
#include "spisor/definition.h"

#define ID_MEMBER "id"
/** Members of the account the accounts service reads and writes too: it sets the first at every claim it grants. */
#define ASKED_MEMBER "lastUsed"
#define COOLING_MEMBER "coolingDownUntil"
#define REASON_MEMBER "cooldownReason"
/** This plugin's own members of the account. */
#define SEEN_MEMBER "clockSeenAt"
#define SET_MEMBER "keySetAt"
#define NAME_MEMBER "name"
#define RANK_MEMBER "rank"
#define MOST_MEMBERS 9

/** The reason an account cools for that was refused, which keeps the status it was refused with. */
typedef struct refusal_reason {
    uint32_t status;
    const char *reason;
} refusal_reason;

static const refusal_reason REFUSALS[] = {
    {400, "key refused with 400"}, {401, "key refused with 401"}, {402, "out of credit"}, {403, "key refused with 403"}};

#define REFUSAL_COUNT (sizeof REFUSALS / sizeof REFUSALS[0])

static spisor_entry number_entry(const char *key, double number) {
    spisor_value value = {SPISOR_VALUE_NUMBER, 0, number, NULL, 0, NULL, NULL, 0};
    spisor_entry entry = {key, strlen(key), value};
    return entry;
}

static spisor_entry text_entry(const char *key, const char *text) {
    spisor_value value = {SPISOR_VALUE_TEXT, 0, 0, text, strlen(text), NULL, NULL, 0};
    spisor_entry entry = {key, strlen(key), value};
    return entry;
}

static void add_number(spisor_entry *members, spisor_value *record, const char *key, const double *number) {
    if (number != NULL) {
        members[record->count++] = number_entry(key, *number);
    }
}

static void add_text(spisor_entry *members, spisor_value *record, const char *key, const char *text) {
    if (text != NULL) {
        members[record->count++] = text_entry(key, text);
    }
}

spisor_status account_record_write(const endpoint_accounts *accounts, const char *store, const char *account,
                                   const account_changes *changes, spisor_refusal *refusal) {
    spisor_entry members[MOST_MEMBERS];
    spisor_value record = {SPISOR_VALUE_RECORD, 0, 0, NULL, 0, NULL, members, 0};
    add_text(members, &record, ID_MEMBER, account);
    add_number(members, &record, SEEN_MEMBER, changes->seen_at);
    add_number(members, &record, ASKED_MEMBER, changes->asked_at);
    add_number(members, &record, COOLING_MEMBER, changes->cooling_until);
    if (changes->model_rests != NULL) {
        const spisor_entry rests = {MODEL_RESTS_MEMBER, strlen(MODEL_RESTS_MEMBER), *changes->model_rests};
        members[record.count++] = rests;
    }
    add_number(members, &record, SET_MEMBER, changes->set_at);
    add_number(members, &record, RANK_MEMBER, changes->rank);
    add_text(members, &record, NAME_MEMBER, changes->name);
    add_text(members, &record, REASON_MEMBER, changes->reason);
    return account_store_write(accounts, store, &record, refusal);
}

spisor_status account_records_list(const endpoint_accounts *accounts, const char *store, forebay_accounts_list_answer *listed,
                                   spisor_refusal *refusal) {
    forebay_accounts_list_argument argument = SPISOR_INIT(forebay_accounts_list_argument);
    forebay_accounts_list_answer empty = SPISOR_INIT(forebay_accounts_list_answer);
    spisor_refusal given = SPISOR_INIT(spisor_refusal);
    *listed = empty;
    argument.store = store;
    spisor_status status = accounts->service->list(accounts->service->context, &argument, listed, &given);
    return account_store_relayed(accounts, status, &given, refusal);
}

void account_records_release(const endpoint_accounts *accounts, forebay_accounts_list_answer *listed) {
    accounts->service->release_list_answer(accounts->service->context, listed);
}

static const char *text_member(const spisor_value *record, const char *key) {
    const spisor_value *value = spisor_value_member(record, key, strlen(key));
    return value != NULL && value->kind == SPISOR_VALUE_TEXT ? value->text : NULL;
}

static double number_member(const spisor_value *record, const char *key) {
    const spisor_value *value = spisor_value_member(record, key, strlen(key));
    return value != NULL && value->kind == SPISOR_VALUE_NUMBER ? value->number : 0;
}

const char *account_record_id(const spisor_value *record) {
    return text_member(record, ID_MEMBER);
}

const char *account_record_name(const spisor_value *record) {
    const char *name = text_member(record, NAME_MEMBER);
    return name == NULL || name[0] == '\0' ? NULL : name;
}

static uint32_t refused_status_of(const spisor_value *record) {
    const char *reason = text_member(record, REASON_MEMBER);
    for (size_t index = 0; reason != NULL && index < REFUSAL_COUNT; index++) {
        if (strcmp(reason, REFUSALS[index].reason) == 0) {
            return REFUSALS[index].status;
        }
    }
    return 0;
}

account_state account_record_state(const spisor_value *record) {
    account_state state;
    state.asked_at = number_member(record, ASKED_MEMBER);
    state.seen_at = fmax(state.asked_at, number_member(record, SEEN_MEMBER));
    state.cooling_until = number_member(record, COOLING_MEMBER);
    state.refused_status = refused_status_of(record);
    state.set_at = number_member(record, SET_MEMBER);
    state.rank = number_member(record, RANK_MEMBER);
    return state;
}

double account_state_cools_until(const account_state *state, double now) {
    return now < state->seen_at ? fmax(state->cooling_until - state->seen_at, 0) + now : state->cooling_until;
}

const char *account_refusal_reason(int64_t status) {
    for (size_t index = 0; index < REFUSAL_COUNT; index++) {
        if (REFUSALS[index].status == status) {
            return REFUSALS[index].reason;
        }
    }
    return NULL;
}
