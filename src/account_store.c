#include "account_store.h"

#include "relay.h"
#include "spisor/file.h"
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
