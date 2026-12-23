#include "noted_keys.h"

#include <string.h>

#include "account_store.h"
#include "keyed_accounts.h"
#include "spisor/allocation.h"
#include "text.h"

/** Named apart from every endpoint's own store, `endpoint.<id>.json`. */
#define NOTES "keys.json"

spisor_status noted_keys_add(const provider_hooks *hooks, const char *id, spisor_refusal *refusal) {
    spisor_value text = {SPISOR_VALUE_TEXT, 0, 0, id, strlen(id), NULL, NULL, 0};
    spisor_entry members[] = {{"id", 2, text}};
    spisor_value note = {SPISOR_VALUE_RECORD, 0, 0, NULL, 0, NULL, members, 1};
    char *store = NULL;
    spisor_status status = account_store_path(&hooks->accounts, NOTES, &store, refusal);
    if (status == SPISOR_OK) {
        status = account_store_write(&hooks->accounts, store, &note, refusal);
    }
    spisor_memory_release(store);
    return status;
}

spisor_status noted_keys_drop(const provider_hooks *hooks, const char *id, spisor_refusal *refusal) {
    char *store = NULL;
    spisor_status status = account_store_path(&hooks->accounts, NOTES, &store, refusal);
    if (status == SPISOR_OK) {
        status = account_store_remove(&hooks->accounts, store, id, refusal);
    }
    spisor_memory_release(store);
    return status;
}

/** The notes, none when there is no store or it cannot be read; OK or OUT_OF_MEMORY. */
static spisor_status read_notes(const provider_hooks *hooks, forebay_accounts_list_answer *notes) {
    const forebay_accounts_definition *service = hooks->accounts.service;
    forebay_accounts_list_argument argument = SPISOR_INIT(forebay_accounts_list_argument);
    char *store = account_store_named(&hooks->accounts, NOTES);
    if (store == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    argument.store = store;
    spisor_status status = service->list(service->context, &argument, notes, NULL);
    spisor_memory_release(store);
    return status == SPISOR_OUT_OF_MEMORY ? status : SPISOR_OK;
}

static int names_an_endpoint(const endpoint_list *endpoints, const char *id) {
    for (size_t index = 0; index < endpoints->count; index++) {
        const char *listed = endpoints->items[index].id;
        if (listed != NULL && text_equals_ignoring_case(listed, id)) {
            return 1;
        }
    }
    return 0;
}

static spisor_status list_key(const provider_hooks *hooks, const char *id, noted_key_listed listed, void *data,
                              spisor_refusal *refusal) {
    keyed_accounts accounts;
    spisor_status status = keyed_accounts_kept(hooks, id, &accounts, refusal);
    if (status == SPISOR_OK) {
        status = keyed_accounts_count(&accounts) == 0 || listed(data, id) ? SPISOR_OK : SPISOR_OUT_OF_MEMORY;
        keyed_accounts_free(&accounts);
    }
    return status;
}

spisor_status noted_keys_list(const provider_hooks *hooks, const endpoint_list *endpoints,
                              noted_key_listed listed, void *data, spisor_refusal *refusal) {
    forebay_accounts_list_answer notes = SPISOR_INIT(forebay_accounts_list_answer);
    spisor_status status = read_notes(hooks, &notes);
    for (size_t index = 0; status == SPISOR_OK && index < notes.count; index++) {
        const spisor_value *id = spisor_value_member(&notes.accounts[index], "id", 2);
        if (id != NULL && id->kind == SPISOR_VALUE_TEXT && text_is_name(id->text) && !names_an_endpoint(endpoints, id->text)) {
            status = list_key(hooks, id->text, listed, data, refusal);
        }
    }
    hooks->accounts.service->release_list_answer(hooks->accounts.service->context, &notes);
    return status;
}
