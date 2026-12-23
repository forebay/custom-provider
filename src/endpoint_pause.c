#include "endpoint_pause.h"

#include "account_record.h"
#include "spisor/allocation.h"
#include "text.h"

/** Named apart from every endpoint's own store, `endpoint.<id>.json`. */
#define PAUSED "paused.json"

static int holds(const forebay_accounts_list_answer *listed, const char *id) {
    for (size_t index = 0; index < listed->count; index++) {
        const char *paused = account_record_id(&listed->accounts[index]);
        if (paused != NULL && text_equals_ignoring_case(paused, id)) {
            return 1;
        }
    }
    return 0;
}

spisor_status endpoint_pause_read(const endpoint_accounts *accounts, const char *id, int *paused, spisor_refusal *refusal) {
    forebay_accounts_list_answer listed;
    char *store = account_store_named(accounts, PAUSED);
    *paused = 0;
    if (store == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    spisor_status status = account_records_list(accounts, store, &listed, refusal);
    *paused = status == SPISOR_OK && holds(&listed, id);
    account_records_release(accounts, &listed);
    spisor_memory_release(store);
    return status;
}

spisor_status endpoint_pause_set(const endpoint_accounts *accounts, const char *id, int paused, spisor_refusal *refusal) {
    const account_changes none = {0};
    char *store = NULL;
    spisor_status status = account_store_path(accounts, PAUSED, &store, refusal);
    if (status == SPISOR_OK) {
        status = paused ? account_record_write(accounts, store, id, &none, refusal)
                        : account_store_remove(accounts, store, id, refusal);
    }
    spisor_memory_release(store);
    return status;
}
