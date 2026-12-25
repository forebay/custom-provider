#include "account_notes.h"

#include <stdio.h>
#include <string.h>

#include "account_record.h"
#include "spisor/allocation.h"

/** Named apart from every provider's own store, `provider.<id>.json`. */
#define NOTES "keys.json"
#define ACCOUNTS_MEMBER "accounts"

int is_account_id(const char *id) {
    size_t length = id == NULL ? 0 : strlen(id);
    return length > 0 && length < PROVIDER_ACCOUNT_BYTES - 2 && id[0] != '0' && strspn(id, "0123456789") == length;
}

char *account_notes_path(const provider_accounts *accounts) {
    return account_store_named(accounts, NOTES);
}

void noted_accounts_free(noted_accounts *noted) {
    spisor_memory_release(noted->ids);
    memset(noted, 0, sizeof *noted);
}

int noted_accounts_hold(const noted_accounts *noted, const char *account) {
    for (size_t index = 0; index < noted->count; index++) {
        if (strcmp(noted->ids[index], account) == 0) {
            return 1;
        }
    }
    return 0;
}

/** Reads the ids of one note, with room for one more; 0 out of memory. */
static int read_ids(const spisor_value *note, noted_accounts *noted) {
    const spisor_value *listed = spisor_value_member(note, ACCOUNTS_MEMBER, strlen(ACCOUNTS_MEMBER));
    size_t count = listed != NULL && listed->kind == SPISOR_VALUE_LIST ? listed->count : 0;
    noted->ids = spisor_memory_allocate_zeroed(count + 1, sizeof *noted->ids);
    for (size_t index = 0; noted->ids != NULL && index < count; index++) {
        const spisor_value *id = &listed->items[index];
        if (id->kind == SPISOR_VALUE_TEXT && is_account_id(id->text) && !noted_accounts_hold(noted, id->text)) {
            snprintf(noted->ids[noted->count++], PROVIDER_ACCOUNT_BYTES, "%s", id->text);
        }
    }
    return noted->ids != NULL;
}

static const spisor_value *note_of(const forebay_accounts_list_answer *notes, const char *id) {
    for (size_t index = 0; index < notes->count; index++) {
        const char *noted = account_record_id(&notes->accounts[index]);
        if (noted != NULL && strcmp(noted, id) == 0) {
            return &notes->accounts[index];
        }
    }
    return NULL;
}

spisor_status account_notes_read(const provider_accounts *accounts, const char *id, noted_accounts *noted,
                                 spisor_refusal *refusal) {
    static const spisor_value NOTHING = {SPISOR_VALUE_RECORD, 0, 0, NULL, 0, NULL, NULL, 0};
    forebay_accounts_list_answer notes;
    char *store = account_notes_path(accounts);
    memset(noted, 0, sizeof *noted);
    if (store == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    spisor_status status = account_records_list(accounts, store, &notes, refusal);
    if (status == SPISOR_OK) {
        const spisor_value *note = note_of(&notes, id);
        status = read_ids(note == NULL ? &NOTHING : note, noted) ? SPISOR_OK : SPISOR_OUT_OF_MEMORY;
    }
    account_records_release(accounts, &notes);
    spisor_memory_release(store);
    return status;
}

static spisor_status write_note(const provider_accounts *accounts, const char *id, const noted_accounts *noted,
                                spisor_refusal *refusal) {
    const spisor_value name = {SPISOR_VALUE_TEXT, 0, 0, id, strlen(id), NULL, NULL, 0};
    spisor_value *ids = spisor_memory_allocate_zeroed(noted->count + 1, sizeof *ids);
    char *store = NULL;
    spisor_status status = ids == NULL ? SPISOR_OUT_OF_MEMORY : account_store_path(accounts, NOTES, &store, refusal);
    if (status == SPISOR_OK && noted->count == 0) {
        status = account_store_remove(accounts, store, id, refusal);
    } else if (status == SPISOR_OK) {
        for (size_t index = 0; index < noted->count; index++) {
            ids[index].kind = SPISOR_VALUE_TEXT;
            ids[index].text = noted->ids[index];
            ids[index].length = strlen(noted->ids[index]);
        }
        const spisor_value listed = {SPISOR_VALUE_LIST, 0, 0, NULL, 0, ids, NULL, noted->count};
        spisor_entry members[] = {{"id", 2, name}, {ACCOUNTS_MEMBER, strlen(ACCOUNTS_MEMBER), listed}};
        const spisor_value note = {SPISOR_VALUE_RECORD, 0, 0, NULL, 0, NULL, members, 2};
        status = account_store_write(accounts, store, &note, refusal);
    }
    spisor_memory_release(store);
    spisor_memory_release(ids);
    return status;
}

spisor_status account_notes_add(const provider_accounts *accounts, const char *id, const char *account,
                                spisor_refusal *refusal) {
    noted_accounts noted;
    spisor_status status = account_notes_read(accounts, id, &noted, refusal);
    if (status == SPISOR_OK && !noted_accounts_hold(&noted, account)) {
        snprintf(noted.ids[noted.count++], PROVIDER_ACCOUNT_BYTES, "%s", account);
        status = write_note(accounts, id, &noted, refusal);
    }
    noted_accounts_free(&noted);
    return status;
}

spisor_status account_notes_drop(const provider_accounts *accounts, const char *id, const char *account,
                                 spisor_refusal *refusal) {
    noted_accounts noted;
    size_t kept = 0;
    spisor_status status = account_notes_read(accounts, id, &noted, refusal);
    for (size_t index = 0; index < noted.count; index++) {
        if (strcmp(noted.ids[index], account) != 0) {
            memmove(noted.ids[kept++], noted.ids[index], sizeof *noted.ids);
        }
    }
    noted.count = kept;
    status = status == SPISOR_OK ? write_note(accounts, id, &noted, refusal) : status;
    noted_accounts_free(&noted);
    return status;
}
