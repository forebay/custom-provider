#include "account_store.h"

#include <string.h>

#include "cJSON.h"
#include "relay.h"
#include "spisor/allocation.h"
#include "spisor/file.h"
#include "spisor/json_file.h"
#include "text.h"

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

spisor_status account_store_is_damaged(const char *store, int *damaged) {
    spisor_json_file_state state = SPISOR_JSON_FILE_UNREADABLE;
    cJSON *read = spisor_read_json_file(store, &state);
    *damaged = state == SPISOR_JSON_FILE_UNREADABLE || (state == SPISOR_JSON_FILE_PARSED && !cJSON_IsObject(read));
    cJSON_Delete(read);
    return state == SPISOR_JSON_FILE_OUT_OF_MEMORY ? SPISOR_OUT_OF_MEMORY : SPISOR_OK;
}

/** Copies what the store holds, nothing for one that cannot be read at all. */
static spisor_status set_aside(const char *store) {
    size_t length = 0;
    spisor_read_outcome outcome = SPISOR_READ_FAILED;
    uint8_t *held = spisor_read_file_reporting(store, &length, &outcome);
    char *aside = text_joined(store, ".damaged", NULL);
    spisor_status status = outcome == SPISOR_READ_OUT_OF_MEMORY || aside == NULL ? SPISOR_OUT_OF_MEMORY : SPISOR_OK;
    if (status == SPISOR_OK && held != NULL) {
        status = spisor_replace_private_file(aside, held, length);
    }
    spisor_memory_release(aside);
    spisor_memory_release(held);
    return status;
}

spisor_status account_store_mend(const char *store, spisor_refusal *refusal) {
    static const char EMPTY[] = "{\"accounts\": []}";
    int damaged = 0;
    spisor_status status = account_store_is_damaged(store, &damaged);
    if (status != SPISOR_OK || !damaged) {
        return status;
    }
    status = set_aside(store);
    if (status == SPISOR_OK) {
        status = spisor_replace_file(store, (const uint8_t *)EMPTY, strlen(EMPTY));
    }
    return status == SPISOR_REFUSED ? spisor_refuse(refusal, "the damaged list of the endpoint's accounts cannot be replaced",
                                                    "check that the plugin's folder for its accounts can be written")
                                    : status;
}
