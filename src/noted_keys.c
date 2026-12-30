#include "noted_keys.h"

#include <string.h>

#include "account_notes.h"
#include "keyed_accounts.h"
#include "spisor/allocation.h"
#include "text.h"

/** The notes, none when there is no store or it cannot be read; OK or OUT_OF_MEMORY. */
static spisor_status read_notes(const connector_hooks *hooks, forebay_accounts_list_answer *notes) {
    const forebay_accounts_definition *service = hooks->accounts.service;
    forebay_accounts_list_argument argument = SPISOR_INIT(forebay_accounts_list_argument);
    char *store = account_notes_path(&hooks->accounts);
    if (store == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    argument.store = store;
    spisor_status status = service->list(service->context, &argument, notes, NULL);
    spisor_memory_release(store);
    return status == SPISOR_OUT_OF_MEMORY ? status : SPISOR_OK;
}

static int names_a_provider(const provider_list *providers, const char *id) {
    for (size_t index = 0; index < providers->count; index++) {
        const char *listed = providers->items[index].id;
        if (listed != NULL && text_equals_ignoring_case(listed, id)) {
            return 1;
        }
    }
    return 0;
}

static spisor_status list_key(const connector_hooks *hooks, const char *id, noted_key_listed listed, void *data,
                              spisor_refusal *refusal) {
    keyed_accounts accounts;
    spisor_status status = keyed_accounts_kept(hooks, id, &accounts, refusal);
    if (status == SPISOR_OK) {
        status = keyed_accounts_count(&accounts) == 0 || listed(data, id) ? SPISOR_OK : SPISOR_OUT_OF_MEMORY;
        keyed_accounts_free(&accounts);
    }
    return status;
}

spisor_status noted_keys_list(const connector_hooks *hooks, const provider_list *providers,
                              noted_key_listed listed, void *data, spisor_refusal *refusal) {
    forebay_accounts_list_answer notes = SPISOR_INIT(forebay_accounts_list_answer);
    spisor_status status = read_notes(hooks, &notes);
    int is_refused = 0;
    for (size_t index = 0; status == SPISOR_OK && index < notes.count; index++) {
        const spisor_value *id = spisor_value_member(&notes.accounts[index], "id", 2);
        if (id != NULL && id->kind == SPISOR_VALUE_TEXT && text_is_name(id->text) && !names_a_provider(providers, id->text)) {
            status = list_key(hooks, id->text, listed, data, refusal);
            is_refused |= status == SPISOR_REFUSED;
            status = status == SPISOR_REFUSED ? SPISOR_OK : status;
        }
    }
    hooks->accounts.service->release_list_answer(hooks->accounts.service->context, &notes);
    return status == SPISOR_OK && is_refused ? SPISOR_REFUSED : status;
}
