#include "removed_keys.h"

#include <string.h>

#include "account_store.h"
#include "endpoint_keys.h"
#include "endpoint_rules.h"
#include "spisor/allocation.h"
#include "text.h"

/** Named apart from every endpoint's own store, `endpoint.<id>.json`. */
#define NOTES "keys.json"

static void log_and_release(const provider_hooks *hooks, provider_log_level level, char *line) {
    if (line != NULL) {
        hooks->log(hooks->log_data, level, line);
    }
    spisor_memory_release(line);
}

spisor_status removed_keys_note(const provider_hooks *hooks, const char *id, spisor_refusal *refusal) {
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

spisor_status removed_keys_drop(const provider_hooks *hooks, const char *id, spisor_refusal *refusal) {
    char *store = NULL;
    spisor_status status = account_store_path(&hooks->accounts, NOTES, &store, refusal);
    if (status == SPISOR_OK) {
        status = account_store_remove(&hooks->accounts, store, id, refusal);
    }
    spisor_memory_release(store);
    return status;
}

/** Deletes the key and then its note, so a key that stays is noted; OK or OUT_OF_MEMORY. */
static spisor_status delete_key(const provider_hooks *hooks, const char *id) {
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    spisor_status status = endpoint_key_remove(hooks->secrets, id, &refusal);
    if (status == SPISOR_OK) {
        status = removed_keys_drop(hooks, id, &refusal);
    }
    if (status == SPISOR_OK) {
        log_and_release(hooks, PROVIDER_LOG_INFO,
                        text_joined("custom-provider deleted the key of the removed endpoint ", id, NULL));
    } else if (status != SPISOR_OUT_OF_MEMORY) {
        log_and_release(hooks, PROVIDER_LOG_WARNING,
                        text_joined("custom-provider could not delete the key of the removed endpoint ", id, ": ",
                                    refusal.detail == NULL ? "no reason was given" : refusal.detail, NULL));
        status = SPISOR_OK;
    }
    spisor_refusal_release(&refusal);
    return status;
}

static spisor_status delete_unlisted(const provider_hooks *hooks, const forebay_accounts_list_answer *notes,
                                     const endpoint_list *endpoints) {
    spisor_status status = SPISOR_OK;
    for (size_t index = 0; status == SPISOR_OK && index < notes->count; index++) {
        const spisor_value *id = spisor_value_member(&notes->accounts[index], "id", 2);
        if (id != NULL && id->kind == SPISOR_VALUE_TEXT && endpoint_named(endpoints, id->text) == NULL) {
            status = delete_key(hooks, id->text);
        }
    }
    return status;
}

/** The notes, none when there is no store or it cannot be read; OK or OUT_OF_MEMORY. */
static spisor_status read_notes(const provider_hooks *hooks, forebay_accounts_list_answer *notes) {
    const forebay_accounts_definition *service = hooks->accounts.service;
    forebay_accounts_list_argument argument = SPISOR_INIT(forebay_accounts_list_argument);
    char *store = text_joined(hooks->accounts.folder, "/" NOTES, NULL);
    if (store == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    argument.store = store;
    spisor_status status = service->list(service->context, &argument, notes, NULL);
    spisor_memory_release(store);
    return status == SPISOR_OUT_OF_MEMORY ? status : SPISOR_OK;
}

/**
 * @implNote The notes are read before the settings: an endpoint added and given its key in between is then not noted
 * yet, where the other order would find its key noted and its endpoint missing, and delete it.
 */
spisor_status removed_keys_delete(const provider_hooks *hooks, provider_settings *settings, spisor_refusal *refusal) {
    forebay_accounts_list_answer notes = SPISOR_INIT(forebay_accounts_list_answer);
    memset(settings, 0, sizeof *settings);
    spisor_status status = read_notes(hooks, &notes);
    if (status == SPISOR_OK) {
        status = provider_settings_read(&hooks->settings, settings, refusal);
    }
    if (status == SPISOR_OK) {
        status = delete_unlisted(hooks, &notes, &settings->endpoints);
    }
    hooks->accounts.service->release_list_answer(hooks->accounts.service->context, &notes);
    return status;
}
