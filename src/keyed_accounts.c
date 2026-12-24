#include "keyed_accounts.h"

#include <string.h>

#include "provider_keys.h"
#include "spisor/allocation.h"
#include "text.h"

/** Whose accounts are asked for: the provider `id`, `item` its settings, NULL to count a key whatever its origin, `model` or NULL. */
typedef struct key_question {
    const connector_hooks *hooks;
    const char *id;
    const provider *item;
    const char *model;
} key_question;

/** Which key the account has, into `*has_key`; OK, REFUSED or OUT_OF_MEMORY. */
static spisor_status look_for_key(const key_question *asked, const char *account, account_key *has_key, spisor_refusal *refusal) {
    char *key = NULL;
    spisor_status status = asked->item == NULL
                               ? provider_key_find(asked->hooks->secrets, asked->id, account, refusal)
                               : provider_key_read(asked->hooks->secrets, asked->item, account, &key, refusal);
    *has_key = status != SPISOR_OK ? KEY_MISSING : key != NULL && provider_key_is_stand_in(key) ? KEY_NOT_GIVEN : KEY_THERE;
    provider_key_release(key);
    return status == SPISOR_NONE ? SPISOR_OK : status;
}

static void leave_out(keyed_accounts *accounts, size_t index) {
    size_t behind = --accounts->list.count - index;
    spisor_memory_release(accounts->list.items[index].name);
    model_rests_free(&accounts->list.items[index].models);
    memmove(&accounts->list.items[index], &accounts->list.items[index + 1], behind * sizeof *accounts->list.items);
    memmove(&accounts->has_key[index], &accounts->has_key[index + 1], behind * sizeof *accounts->has_key);
}

/** @implNote The list holds what the store does not when it may only have been lost, since that must hide no key. */
static void leave_out_absent(keyed_accounts *accounts) {
    for (size_t index = accounts->list.count; index-- > 0 && accounts->list.count > 1;) {
        if (!accounts->list.items[index].is_stored && !accounts->has_key[index]) {
            leave_out(accounts, index);
        }
    }
}

static spisor_status read_keyed(const key_question *asked, keyed_accounts *accounts, spisor_refusal *refusal) {
    memset(accounts, 0, sizeof *accounts);
    spisor_status status = provider_accounts_list(&asked->hooks->accounts, asked->id, asked->hooks->now(), &accounts->list,
                                                  refusal);
    if (status == SPISOR_OK && asked->model != NULL) {
        provider_accounts_look_at_model(&accounts->list, asked->model);
    }
    if (status == SPISOR_OK) {
        accounts->has_key = spisor_memory_allocate_zeroed(accounts->list.count, sizeof *accounts->has_key);
        status = accounts->has_key == NULL ? SPISOR_OUT_OF_MEMORY : SPISOR_OK;
    }
    for (size_t index = 0; status == SPISOR_OK && index < accounts->list.count; index++) {
        status = look_for_key(asked, accounts->list.items[index].id, &accounts->has_key[index], refusal);
    }
    if (status != SPISOR_OK) {
        keyed_accounts_free(accounts);
        return status;
    }
    leave_out_absent(accounts);
    return status;
}

spisor_status keyed_accounts_of(const connector_hooks *hooks, const provider *item, keyed_accounts *accounts,
                                spisor_refusal *refusal) {
    return keyed_accounts_for_model(hooks, item, NULL, accounts, refusal);
}

spisor_status keyed_accounts_for_model(const connector_hooks *hooks, const provider *item, const char *model,
                                       keyed_accounts *accounts, spisor_refusal *refusal) {
    const key_question asked = {hooks, item->id, item, model};
    return read_keyed(&asked, accounts, refusal);
}

spisor_status keyed_accounts_kept(const connector_hooks *hooks, const char *id, keyed_accounts *accounts,
                                  spisor_refusal *refusal) {
    const key_question asked = {hooks, id, NULL, NULL};
    return read_keyed(&asked, accounts, refusal);
}

size_t keyed_accounts_count(const keyed_accounts *accounts) {
    size_t count = 0;
    for (size_t index = 0; index < accounts->list.count; index++) {
        count += accounts->has_key[index] ? 1 : 0;
    }
    return count;
}

void keyed_accounts_free(keyed_accounts *accounts) {
    spisor_memory_release(accounts->has_key);
    provider_accounts_free(&accounts->list);
    accounts->has_key = NULL;
}

char *account_told(const provider_account *account) {
    return account->name == NULL ? text_joined("account ", account->id, NULL)
                                 : text_joined("account ", account->id, " (", account->name, ")", NULL);
}
