#include "account_store.h"

#include <string.h>

#include "cJSON.h"
#include "pause.h"
#include "relay.h"
#include "spisor/allocation.h"
#include "spisor/file.h"
#include "spisor/json_file.h"
#include "text.h"

#define READ_TRIES 20

char *account_store_named(const endpoint_accounts *accounts, const char *name) {
    return text_joined(accounts->folder, "/", name, NULL);
}

spisor_status account_store_path(const endpoint_accounts *accounts, const char *name, char **store,
                                 spisor_refusal *refusal) {
    spisor_status made = spisor_make_directories(accounts->folder);
    if (made != SPISOR_OK) {
        return made == SPISOR_OUT_OF_MEMORY
                   ? made
                   : spisor_refuse(refusal, "the plugin's folder for its accounts cannot be made", NULL);
    }
    *store = account_store_named(accounts, name);
    return *store == NULL ? SPISOR_OUT_OF_MEMORY : SPISOR_OK;
}

spisor_status account_store_relayed(const endpoint_accounts *accounts, spisor_status status, spisor_refusal *given,
                                    spisor_refusal *refusal) {
    return relay_refusal(status, given, accounts->service->release_refusal, accounts->service->context, refusal);
}

spisor_status account_store_write(const endpoint_accounts *accounts, const char *store, const spisor_value *account,
                                  spisor_refusal *refusal) {
    forebay_accounts_upsert_argument argument = SPISOR_INIT(forebay_accounts_upsert_argument);
    forebay_accounts_upsert_answer answer = SPISOR_INIT(forebay_accounts_upsert_answer);
    spisor_refusal given = SPISOR_INIT(spisor_refusal);
    argument.store = store;
    argument.account = account;
    spisor_status status = accounts->service->upsert(accounts->service->context, &argument, &answer, &given);
    return account_store_relayed(accounts, status, &given, refusal);
}

spisor_status account_store_remove(const endpoint_accounts *accounts, const char *store, const char *id,
                                   spisor_refusal *refusal) {
    forebay_accounts_remove_argument argument = SPISOR_INIT(forebay_accounts_remove_argument);
    forebay_accounts_remove_answer answer = SPISOR_INIT(forebay_accounts_remove_answer);
    spisor_refusal given = SPISOR_INIT(spisor_refusal);
    argument.store = store;
    argument.id = id;
    spisor_status status = accounts->service->remove(accounts->service->context, &argument, &answer, &given);
    return account_store_relayed(accounts, status, &given, refusal);
}

/** Reads the store, a few times when it is there and cannot be read; `*held` freed by the caller, NULL for one that is absent. */
static spisor_status read_store(const char *store, uint8_t **held, size_t *length, store_condition *condition) {
    spisor_read_outcome outcome = SPISOR_READ_FAILED;
    *held = NULL;
    *condition = STORE_WHOLE;
    for (int tries = 0; tries < READ_TRIES; tries++) {
        if (spisor_probe_file(store) == SPISOR_FILE_MISSING) {
            return SPISOR_OK;
        }
        *held = spisor_read_file_reporting(store, length, &outcome);
        if (*held != NULL || outcome == SPISOR_READ_OUT_OF_MEMORY) {
            return *held != NULL ? SPISOR_OK : SPISOR_OUT_OF_MEMORY;
        }
        pause_briefly();
    }
    *condition = STORE_UNREADABLE;
    return SPISOR_OK;
}

static spisor_status judge(const uint8_t *held, size_t length, store_condition *condition) {
    spisor_json_file_state state = SPISOR_JSON_FILE_UNREADABLE;
    cJSON *read = spisor_parse_json_text(held, length, &state);
    *condition = cJSON_IsObject(read) ? STORE_WHOLE : STORE_DAMAGED;
    cJSON_Delete(read);
    return state == SPISOR_JSON_FILE_OUT_OF_MEMORY ? SPISOR_OUT_OF_MEMORY : SPISOR_OK;
}

/** Reads and judges it; `*held` as read_store has it. */
static spisor_status look_at(const char *store, uint8_t **held, size_t *length, store_condition *condition) {
    spisor_status status = read_store(store, held, length, condition);
    return status == SPISOR_OK && *held != NULL ? judge(*held, *length, condition) : status;
}

spisor_status account_store_condition(const char *store, store_condition *condition) {
    uint8_t *held = NULL;
    size_t length = 0;
    spisor_status status = look_at(store, &held, &length, condition);
    spisor_memory_release(held);
    return status;
}

/** Empties the store once `held`, what it was read to hold, is kept beside it. */
static spisor_status replace_damaged(const char *store, const uint8_t *held, size_t length, spisor_refusal *refusal) {
    static const char EMPTY[] = "{\"accounts\": []}";
    char *aside = text_joined(store, ".damaged", NULL);
    spisor_status status = aside == NULL ? SPISOR_OUT_OF_MEMORY : spisor_replace_private_file(aside, held, length);
    if (status == SPISOR_OK) {
        status = spisor_replace_file(store, (const uint8_t *)EMPTY, strlen(EMPTY));
    }
    spisor_memory_release(aside);
    return status == SPISOR_REFUSED ? spisor_refuse(refusal, "the damaged list of the provider's accounts cannot be replaced",
                                                    "check that the plugin's folder for its accounts can be written")
                                    : status;
}

spisor_status account_store_mend(const char *store, spisor_refusal *refusal) {
    uint8_t *held = NULL;
    size_t length = 0;
    store_condition condition = STORE_WHOLE;
    spisor_status status = look_at(store, &held, &length, &condition);
    if (status == SPISOR_OK && condition == STORE_UNREADABLE) {
        status = spisor_refuse(refusal, "the list of the provider's accounts could not be read now", "try again in a moment");
    } else if (status == SPISOR_OK && condition == STORE_DAMAGED) {
        status = replace_damaged(store, held, length, refusal);
    }
    spisor_memory_release(held);
    return status;
}
