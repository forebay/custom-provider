#include "provider_items.h"

#include <string.h>

#include "account_items.h"
#include "catalog.h"
#include "provider_pause.h"
#include "provider_rules.h"
#include "keyed_accounts.h"
#include "noted_keys.h"
#include "connector_settings.h"
#include "several_accounts.h"
#include "spisor/allocation.h"
#include "text.h"

static const item_words REPAIR_IT = {"problem", NULL,
                                     "repair it in the providers setting, or remove it and add it again"};
static const item_words DAMAGED = {"problem", "the list of its accounts is damaged, so no request is sent to it",
                                   "try again, which keeps every key and forgets the accounts' names, order and limits"};
static const item_words UNREADABLE = {"problem", "the list of its accounts could not be read now", "look again in a moment"};
/** `said` is why, behind it, and the refusal's own fix stands before this one. */
static const item_words UNREAD = {"problem", "its keys could not be read: ", "look again once your saved keys can be read"};
static const char KEPT_UNREAD[] = "a key no provider uses may be saved, which could not be read: ";
static const item_words KEY_UNUSED = {"unused", "a saved key no provider uses",
                                      "add the provider again, or remove the key"};

static int add_size(cJSON *shown, const char *name, uint64_t size) {
    return size == 0 || cJSON_AddNumberToObject(shown, name, (double)size) != NULL;
}

static int add_efforts(cJSON *shown, const effort_list *efforts) {
    cJSON *names = efforts->is_stated ? cJSON_AddArrayToObject(shown, "efforts") : NULL;
    for (size_t index = 0; names != NULL && effort_name(index) != NULL; index++) {
        cJSON *name = effort_is_listed(efforts, index) ? cJSON_CreateString(effort_name(index)) : NULL;
        if (effort_is_listed(efforts, index) && !cJSON_AddItemToArray(names, name)) {
            cJSON_Delete(name);
            return 0;
        }
    }
    return names != NULL || !efforts->is_stated;
}

static int add_sampling(cJSON *shown, const sampling_word *sampling) {
    return !sampling->is_stated || cJSON_AddBoolToObject(shown, "sampling", sampling->is_taken) != NULL;
}

/** The model as the setting takes it: its id alone, or a record when more is said of it; NULL out of memory. */
static cJSON *shown_model(const provider_model *model) {
    if (model->sizes.context == 0 && model->sizes.output == 0 && !model->efforts.is_stated && !model->sampling.is_stated) {
        return cJSON_CreateString(model->id);
    }
    cJSON *shown = cJSON_CreateObject();
    if (shown == NULL || !item_add_text(shown, "id", model->id) || !add_size(shown, "context", model->sizes.context) ||
        !add_size(shown, "output", model->sizes.output) || !add_efforts(shown, &model->efforts) ||
        !add_sampling(shown, &model->sampling)) {
        cJSON_Delete(shown);
        return NULL;
    }
    return shown;
}

static int add_models(const provider *item, cJSON *shown) {
    cJSON *models = cJSON_AddArrayToObject(shown, "models");
    for (size_t index = 0; models != NULL && index < item->model_count; index++) {
        cJSON *model = shown_model(&item->models[index]);
        if (!cJSON_AddItemToArray(models, model)) {
            cJSON_Delete(model);
            return 0;
        }
    }
    return models != NULL;
}

/** Says why the provider's keys cannot be read, and nothing of them; a paused one stays paused. */
static spisor_status say_unread(cJSON *shown, int is_paused, const spisor_refusal *refusal) {
    const char *why = refusal->detail == NULL ? "nobody said why" : refusal->detail;
    char *said = text_joined(is_paused ? "paused; " : "", UNREAD.said, why, NULL);
    const item_words words = {is_paused ? ITEM_PAUSED.state : UNREAD.state, said,
                              refusal->fix == NULL ? UNREAD.fix : refusal->fix};
    spisor_status status = said == NULL ? SPISOR_OUT_OF_MEMORY : item_say(shown, words);
    spisor_memory_release(said);
    return status;
}

/** What is said of the provider's accounts, or that it is paused, and then of each where it has several. */
static spisor_status say_keyed(const account_view *view, const keyed_accounts *accounts, cJSON *shown) {
    spisor_status status = view->is_paused || accounts->list.count == 1
                               ? account_item_say(view, &accounts->list.items[0], accounts->has_key[0],
                                                  provider_warning(view->item), shown)
                               : several_accounts_say(accounts, view->item, view->now, shown);
    return status == SPISOR_OK ? account_items_add(view, accounts, shown) : status;
}

static spisor_status say_accounts(const connector_hooks *hooks, const provider *item, int is_paused, cJSON *shown) {
    keyed_accounts accounts;
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    const account_view view = {item, hooks->now(), is_paused};
    spisor_status status = keyed_accounts_of(hooks, item, &accounts, &refusal);
    if (status == SPISOR_OK) {
        status = say_keyed(&view, &accounts, shown);
        keyed_accounts_free(&accounts);
    } else if (status == SPISOR_REFUSED) {
        status = say_unread(shown, is_paused, &refusal);
    }
    spisor_refusal_release(&refusal);
    return status;
}

static spisor_status say_of_provider(const connector_hooks *hooks, const provider *item, cJSON *shown,
                                     spisor_refusal *refusal) {
    int paused = 0;
    store_condition condition = STORE_WHOLE;
    if (item->problem != NULL) {
        item_words words = REPAIR_IT;
        words.said = item->problem;
        return item_say(shown, words);
    }
    spisor_status status = provider_pause_read(&hooks->accounts, item->id, &paused, refusal);
    if (status != SPISOR_OK) {
        return status;
    }
    status = provider_accounts_condition(&hooks->accounts, item->id, &condition);
    if (status != SPISOR_OK) {
        return status;
    }
    if (condition != STORE_WHOLE) {
        return item_say(shown, paused ? ITEM_PAUSED : condition == STORE_DAMAGED ? DAMAGED : UNREADABLE);
    }
    return say_accounts(hooks, item, paused, shown);
}

/**
 * Offers the address the list has for the provider's service now, where the item has nothing more pressing to fix.
 *
 * @implNote Never taken over by itself: a key goes only where its user sent it.
 */
static int offer_address(const provider *item, cJSON *shown) {
    const char *address = service_address(item->service);
    if (address == NULL || strcmp(address, item->base_url) == 0 || cJSON_HasObjectItem(shown, "fix")) {
        return 1;
    }
    char *offer = text_joined("the list of services has another address for it now, ", address,
                              "; to have your key and prompts go there, remove the provider and add it again", NULL);
    int added = offer != NULL && item_add_text(shown, "fix", offer);
    spisor_memory_release(offer);
    return added;
}

/** @implNote A skipped provider's base url is left out, since one is skipped for holding a password. */
static int add_facts(const provider *item, cJSON *shown) {
    const char *warning = provider_warning(item);
    return item->problem != NULL ||
           (item_add_text(shown, "baseUrl", item->base_url) && item_add_text(shown, "format", item->format_name) &&
            add_models(item, shown) && offer_address(item, shown) && (warning == NULL || item_add_text(shown, "warning", warning)));
}

static const char *label_of(const provider *item) {
    if (item->label != NULL && item->label[0] != '\0') {
        return item->label;
    }
    return item->id == NULL ? "a provider without an id" : item->id;
}

/** A new item at the end of `items`, named `label` and `id`, NULL for none; NULL out of memory. */
static cJSON *add_item(cJSON *items, const char *id, const char *label) {
    cJSON *shown = cJSON_CreateObject();
    if (!cJSON_AddItemToArray(items, shown)) {
        cJSON_Delete(shown);
        return NULL;
    }
    return (id == NULL || item_add_text(shown, "id", id)) && item_add_text(shown, "label", label) ? shown : NULL;
}

static spisor_status add_provider(const connector_hooks *hooks, const provider *item, cJSON *items,
                                  spisor_refusal *refusal) {
    cJSON *shown = add_item(items, item->id, label_of(item));
    spisor_status status = shown == NULL ? SPISOR_OUT_OF_MEMORY : say_of_provider(hooks, item, shown, refusal);
    return status == SPISOR_OK && !add_facts(item, shown) ? SPISOR_OUT_OF_MEMORY : status;
}

static int add_unused_key(void *items, const char *id) {
    cJSON *shown = add_item(items, id, id);
    return shown != NULL && item_say(shown, KEY_UNUSED) == SPISOR_OK && item_add_credential(shown, KEY_THERE);
}

/** Adds `item`, the provider that alone serves the model, whose id is led by the provider's and a slash. */
static int add_serving_item(cJSON *shown, const char *id) {
    size_t length = strcspn(id, "/");
    char *provider = spisor_memory_allocate(length + 1);
    if (provider == NULL) {
        return 0;
    }
    memcpy(provider, id, length);
    provider[length] = '\0';
    int added = item_add_text(shown, "item", provider);
    spisor_memory_release(provider);
    return added;
}

static int add_served_model(cJSON *models, const forebay_catalog_model *served) {
    cJSON *shown = cJSON_CreateObject();
    if (!cJSON_AddItemToArray(models, shown)) {
        cJSON_Delete(shown);
        return 0;
    }
    return item_add_text(shown, "id", served->id) && item_add_text(shown, "name", served->name) &&
           add_serving_item(shown, served->id) && add_size(shown, "context", served->has_context ? served->context : 0);
}

/** Adds the models `forebay.connector` serves, under the ids and names it gives them. */
static spisor_status add_served(const provider_list *providers, cJSON *answer) {
    forebay_connector_models_answer catalog = SPISOR_INIT(forebay_connector_models_answer);
    cJSON *models = cJSON_AddArrayToObject(answer, "models");
    spisor_status status = models == NULL ? SPISOR_OUT_OF_MEMORY : catalog_fill(providers, &catalog);
    for (size_t index = 0; status == SPISOR_OK && index < catalog.model_count; index++) {
        status = add_served_model(models, &catalog.models[index]) ? SPISOR_OK : SPISOR_OUT_OF_MEMORY;
    }
    catalog_release(&catalog);
    return status;
}

/** Adds the text to the answer's `problems`, which are there only when there is any. */
static spisor_status add_problem(cJSON *answer, const char *text) {
    cJSON *problems = cJSON_GetObjectItemCaseSensitive(answer, "problems");
    problems = problems == NULL ? cJSON_AddArrayToObject(answer, "problems") : problems;
    cJSON *problem = problems == NULL ? NULL : cJSON_CreateString(text);
    if (!cJSON_AddItemToArray(problems, problem)) {
        cJSON_Delete(problem);
        return SPISOR_OUT_OF_MEMORY;
    }
    return SPISOR_OK;
}

/** What is wrong with the numbers a default stands in for. */
static spisor_status add_number_problems(const connector_settings *settings, cJSON *answer) {
    spisor_status status = SPISOR_OK;
    for (size_t index = 0; status == SPISOR_OK && index < settings->problem_count; index++) {
        status = add_problem(answer, settings->problems[index]);
    }
    return status;
}

/** Adds the keys no provider uses, or that they could not all be read, which hides nothing else. */
static spisor_status add_kept_keys(const connector_hooks *hooks, const provider_list *providers, cJSON *items,
                                   cJSON *answer) {
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    spisor_status status = noted_keys_list(hooks, providers, add_unused_key, items, &refusal);
    if (status == SPISOR_REFUSED) {
        char *problem = text_joined(KEPT_UNREAD, refusal.detail == NULL ? "nobody said why" : refusal.detail, NULL);
        status = problem == NULL ? SPISOR_OUT_OF_MEMORY : add_problem(answer, problem);
        spisor_memory_release(problem);
    }
    spisor_refusal_release(&refusal);
    return status;
}

static spisor_status add_items(const connector_hooks *hooks, const provider_list *providers, cJSON *answer,
                               spisor_refusal *refusal) {
    cJSON *items = cJSON_AddArrayToObject(answer, "items");
    spisor_status status = items == NULL ? SPISOR_OUT_OF_MEMORY : SPISOR_OK;
    for (size_t index = 0; status == SPISOR_OK && index < providers->count; index++) {
        status = add_provider(hooks, &providers->items[index], items, refusal);
    }
    return status == SPISOR_OK ? add_kept_keys(hooks, providers, items, answer) : status;
}

spisor_status provider_items_list(const connector_hooks *hooks, cJSON *answer, spisor_refusal *refusal) {
    connector_settings settings;
    spisor_status status = connector_settings_read(&hooks->settings, hooks->http, &settings, refusal);
    if (status == SPISOR_OK && !item_add_text(answer, "provider", CATALOG_CONNECTOR_NAME)) {
        status = SPISOR_OUT_OF_MEMORY;
    }
    if (status == SPISOR_OK) {
        status = add_items(hooks, &settings.providers, answer, refusal);
    }
    if (status == SPISOR_OK) {
        status = add_served(&settings.providers, answer);
    }
    if (status == SPISOR_OK) {
        status = add_number_problems(&settings, answer);
    }
    connector_settings_release(&settings);
    return status;
}
