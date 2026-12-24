#include "account_terms.h"

#include <string.h>

#include "provider_origin.h"
#include "keyed_accounts.h"
#include "spisor/allocation.h"
#include "text.h"

/** Whether the url is on `origin`, into `*is_there`; 0 out of memory. */
static int check_origin(const char *url, const char *origin, int *is_there) {
    char *own = NULL;
    int whole = provider_origin(url, &own);
    *is_there = own != NULL && strcmp(own, origin) == 0;
    spisor_memory_release(own);
    return whole;
}

/** What the terms of the listed service on `origin` say, into `*warning`, NULL for none; 0 out of memory. */
static int find_warning(const service_list *services, const char *origin, const char **warning) {
    int is_there = 0;
    *warning = NULL;
    for (size_t index = 0; !is_there && index < service_count(services); index++) {
        const spisor_value *service = service_at(services, index);
        const char *address = service_address(service);
        if (address != NULL && !check_origin(address, origin, &is_there)) {
            return 0;
        }
        *warning = is_there ? service_accounts_warning(service) : NULL;
    }
    return 1;
}

static spisor_status check_key(const custom_connector *connector, const provider *item, int *has_key,
                               spisor_refusal *refusal) {
    keyed_accounts accounts;
    memset(&accounts, 0, sizeof accounts);
    spisor_status status = keyed_accounts_of(&connector->hooks, item, &accounts, refusal);
    *has_key = status == SPISOR_OK && keyed_accounts_count(&accounts) > 0;
    keyed_accounts_free(&accounts);
    return status;
}

/** Whether any usable provider on `origin` has a key, into `*has_key`. */
static spisor_status find_key(const custom_connector *connector, const provider_list *providers, const char *origin,
                              int *has_key, spisor_refusal *refusal) {
    spisor_status status = SPISOR_OK;
    *has_key = 0;
    for (size_t index = 0; status == SPISOR_OK && !*has_key && index < providers->count; index++) {
        const provider *item = &providers->items[index];
        int is_there = 0;
        if (item->problem == NULL && !check_origin(item->base_url, origin, &is_there)) {
            return SPISOR_OUT_OF_MEMORY;
        }
        if (is_there) {
            status = check_key(connector, item, has_key, refusal);
        }
    }
    return status;
}

static spisor_status say_question(const char *warning, cJSON *answer) {
    char *words = text_joined(warning, " Add another one all the same?", NULL);
    cJSON *ask = words == NULL ? NULL : cJSON_AddObjectToObject(answer, "ask");
    int whole = ask != NULL && cJSON_AddStringToObject(ask, "input", "agree") != NULL &&
                cJSON_AddStringToObject(ask, "say", words) != NULL;
    spisor_memory_release(words);
    return whole ? SPISOR_OK : SPISOR_OUT_OF_MEMORY;
}

spisor_status account_terms_ask(const custom_connector *connector, const provider_list *providers, const provider *item,
                                cJSON *answer, int *asks, spisor_refusal *refusal) {
    char *origin = NULL;
    const char *warning = NULL;
    *asks = 0;
    if (!provider_origin(item->base_url, &origin)) {
        return SPISOR_OUT_OF_MEMORY;
    }
    spisor_status status = origin == NULL || find_warning(connector->services, origin, &warning) ? SPISOR_OK
                                                                                                : SPISOR_OUT_OF_MEMORY;
    if (status == SPISOR_OK && warning != NULL) {
        status = find_key(connector, providers, origin, asks, refusal);
    }
    if (status == SPISOR_OK && *asks) {
        status = say_question(warning, answer);
    }
    spisor_memory_release(origin);
    return status;
}
