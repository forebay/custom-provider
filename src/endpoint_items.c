#include "endpoint_items.h"

#include <stdio.h>
#include <string.h>

#include "account_words.h"
#include "catalog.h"
#include "endpoint_pause.h"
#include "endpoint_rules.h"
#include "keyed_accounts.h"
#include "noted_keys.h"
#include "provider_settings.h"
#include "several_accounts.h"
#include "spisor/allocation.h"
#include "text.h"

#define REFUSED_BYTES 48
#define NO_CREDIT_STATUS 402

/** What an item says of its endpoint; `said` and `fix` NULL for nothing. */
typedef struct item_words {
    const char *state;
    const char *said;
    const char *fix;
} item_words;

static const item_words REPAIR_IT = {"problem", NULL,
                                     "repair it in the endpoints setting, or remove it and add it again"};
static const item_words NEEDS_KEY = {"problem", "no key saved for this address", "set its key"};
static const item_words REFUSED_KEY = {"problem", NULL, "set a new key"};
static const item_words NO_CREDIT = {"problem", "the account has no credit left", "top it up at the vendor, then try again"};
static const item_words DAMAGED = {"problem", "the list of its accounts is damaged, so no request is sent to it",
                                   "try again, which keeps every key and forgets the accounts' names, order and limits"};
static const item_words UNREADABLE = {"problem", "the list of its accounts could not be read now", "look again in a moment"};
static const item_words PAUSED = {"paused", "paused", NULL};
static const item_words LIMITED = {"limited", NULL, NULL};
static const item_words KEY_SAVED = {"ready", "key saved", NULL};
static const item_words KEY_NOT_NEEDED = {"ready", "no key", NULL};
static const item_words KEY_MAYBE_FORGOTTEN = {"ready", "no key; if it was forgotten, set one", NULL};
static const item_words KEY_UNUSED = {"unused", "a saved key no provider uses",
                                      "add the provider again, or remove the key"};

static int add_text(cJSON *shown, const char *name, const char *text) {
    return cJSON_AddStringToObject(shown, name, text) != NULL;
}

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
static cJSON *shown_model(const endpoint_model *model) {
    if (model->sizes.context == 0 && model->sizes.output == 0 && !model->efforts.is_stated && !model->sampling.is_stated) {
        return cJSON_CreateString(model->id);
    }
    cJSON *shown = cJSON_CreateObject();
    if (shown == NULL || !add_text(shown, "id", model->id) || !add_size(shown, "context", model->sizes.context) ||
        !add_size(shown, "output", model->sizes.output) || !add_efforts(shown, &model->efforts) ||
        !add_sampling(shown, &model->sampling)) {
        cJSON_Delete(shown);
        return NULL;
    }
    return shown;
}

static int add_models(const endpoint *item, cJSON *shown) {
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

static spisor_status say(cJSON *shown, item_words words) {
    int said = add_text(shown, "state", words.state) && (words.said == NULL || add_text(shown, "said", words.said)) &&
               (words.fix == NULL || add_text(shown, "fix", words.fix));
    return said ? SPISOR_OK : SPISOR_OUT_OF_MEMORY;
}

static spisor_status say_refused(cJSON *shown, uint32_t status) {
    char said[REFUSED_BYTES];
    item_words words = REFUSED_KEY;
    if (status == NO_CREDIT_STATUS) {
        return say(shown, NO_CREDIT);
    }
    snprintf(said, sizeof said, "the key was refused with %u", (unsigned)status);
    words.said = said;
    return say(shown, words);
}

static spisor_status say_limited(cJSON *shown, double until) {
    spisor_status status = say(shown, LIMITED);
    return status == SPISOR_OK && cJSON_AddNumberToObject(shown, "until", until) == NULL ? SPISOR_OUT_OF_MEMORY
                                                                                          : status;
}

/** What is said of an account nothing was refused to. */
static item_words words_of_key(const endpoint *item, account_key has_key) {
    if (has_key == KEY_THERE) {
        return KEY_SAVED;
    }
    return service_takes_no_key(item->service) || endpoint_warning(item) != NULL ? KEY_NOT_NEEDED : KEY_MAYBE_FORGOTTEN;
}

/** A key that is there, or not needed, and was not refused: which models it is limited for, and what others in the network can read of it. */
static spisor_status say_saved(cJSON *shown, const endpoint *item, const endpoint_account *account, account_key has_key,
                               double now) {
    const char *warning = endpoint_warning(item);
    item_words words = words_of_key(item, has_key);
    char *limits = account_model_limits_told(account, now);
    char *said = limits == NULL ? NULL
                                : text_joined(words.said, limits[0] == '\0' ? "" : ", ", limits, warning == NULL ? "" : ". ",
                                              warning == NULL ? "" : warning, NULL);
    words.said = said;
    spisor_status status = said == NULL ? SPISOR_OUT_OF_MEMORY : say(shown, words);
    spisor_memory_release(said);
    spisor_memory_release(limits);
    return status;
}

static spisor_status say_account(const endpoint_account *account, account_key has_key, const endpoint *item, double now, cJSON *shown) {
    if (!has_key) {
        return say(shown, NEEDS_KEY);
    }
    if (account->refused_status != 0) {
        return say_refused(shown, account->refused_status);
    }
    double until = account_limited_until(account, item);
    return until != 0 ? say_limited(shown, until) : say_saved(shown, item, account, has_key, now);
}

static spisor_status say_keyed(const provider_hooks *hooks, const endpoint *item, cJSON *shown, spisor_refusal *refusal) {
    keyed_accounts accounts;
    spisor_status status = keyed_accounts_of(hooks, item, &accounts, refusal);
    if (status == SPISOR_OK) {
        status = accounts.list.count == 1
                     ? say_account(&accounts.list.items[0], accounts.has_key[0], item, hooks->now(), shown)
                     : several_accounts_say(&accounts, item, hooks->now(), shown);
        keyed_accounts_free(&accounts);
    }
    return status;
}

static spisor_status say_of_endpoint(const provider_hooks *hooks, const endpoint *item, cJSON *shown,
                                     spisor_refusal *refusal) {
    int paused = 0;
    store_condition condition = STORE_WHOLE;
    if (item->problem != NULL) {
        item_words words = REPAIR_IT;
        words.said = item->problem;
        return say(shown, words);
    }
    spisor_status status = endpoint_pause_read(&hooks->accounts, item->id, &paused, refusal);
    if (status != SPISOR_OK) {
        return status;
    }
    if (paused) {
        return say(shown, PAUSED);
    }
    status = endpoint_accounts_condition(&hooks->accounts, item->id, &condition);
    if (status != SPISOR_OK) {
        return status;
    }
    if (condition != STORE_WHOLE) {
        return say(shown, condition == STORE_DAMAGED ? DAMAGED : UNREADABLE);
    }
    return say_keyed(hooks, item, shown, refusal);
}

/**
 * Offers the address the list has for the endpoint's service now, where the item has nothing more pressing to fix.
 *
 * @implNote Never taken over by itself: a key goes only where its user sent it.
 */
static int offer_address(const endpoint *item, cJSON *shown) {
    const char *address = service_address(item->service);
    if (address == NULL || strcmp(address, item->base_url) == 0 || cJSON_HasObjectItem(shown, "fix")) {
        return 1;
    }
    char *offer = text_joined("the list of services has another address for it now, ", address,
                              "; to have your key and prompts go there, remove the provider and add it again", NULL);
    int added = offer != NULL && add_text(shown, "fix", offer);
    spisor_memory_release(offer);
    return added;
}

/** @implNote A skipped endpoint's base url is left out, since one is skipped for holding a password. */
static int add_facts(const endpoint *item, cJSON *shown) {
    const char *warning = endpoint_warning(item);
    return item->problem != NULL ||
           (add_text(shown, "baseUrl", item->base_url) && add_text(shown, "format", item->format_name) &&
            add_models(item, shown) && offer_address(item, shown) && (warning == NULL || add_text(shown, "warning", warning)));
}

static const char *label_of(const endpoint *item) {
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
    return (id == NULL || add_text(shown, "id", id)) && add_text(shown, "label", label) ? shown : NULL;
}

static spisor_status add_endpoint(const provider_hooks *hooks, const endpoint *item, cJSON *items,
                                  spisor_refusal *refusal) {
    cJSON *shown = add_item(items, item->id, label_of(item));
    spisor_status status = shown == NULL ? SPISOR_OUT_OF_MEMORY : say_of_endpoint(hooks, item, shown, refusal);
    return status == SPISOR_OK && !add_facts(item, shown) ? SPISOR_OUT_OF_MEMORY : status;
}

static int add_unused_key(void *items, const char *id) {
    cJSON *shown = add_item(items, id, id);
    return shown != NULL && say(shown, KEY_UNUSED) == SPISOR_OK;
}

/** Adds `item`, the endpoint that alone serves the model, whose id is led by the endpoint's and a slash. */
static int add_serving_item(cJSON *shown, const char *id) {
    size_t length = strcspn(id, "/");
    char *endpoint = spisor_memory_allocate(length + 1);
    if (endpoint == NULL) {
        return 0;
    }
    memcpy(endpoint, id, length);
    endpoint[length] = '\0';
    int added = add_text(shown, "item", endpoint);
    spisor_memory_release(endpoint);
    return added;
}

static int add_served_model(cJSON *models, const forebay_catalog_model *served) {
    cJSON *shown = cJSON_CreateObject();
    if (!cJSON_AddItemToArray(models, shown)) {
        cJSON_Delete(shown);
        return 0;
    }
    return add_text(shown, "id", served->id) && add_text(shown, "name", served->name) &&
           add_serving_item(shown, served->id);
}

/** Adds the models `forebay.provider` serves, under the ids and names it gives them. */
static spisor_status add_served(const endpoint_list *endpoints, cJSON *answer) {
    forebay_provider_models_answer catalog = SPISOR_INIT(forebay_provider_models_answer);
    cJSON *models = cJSON_AddArrayToObject(answer, "models");
    spisor_status status = models == NULL ? SPISOR_OUT_OF_MEMORY : catalog_fill(endpoints, &catalog);
    for (size_t index = 0; status == SPISOR_OK && index < catalog.provider.model_count; index++) {
        status = add_served_model(models, &catalog.provider.models[index]) ? SPISOR_OK : SPISOR_OUT_OF_MEMORY;
    }
    catalog_release(&catalog);
    return status;
}

/** Adds `problems`, what is wrong with the numbers a default stands in for, when there is any. */
static spisor_status add_problems(const provider_settings *settings, cJSON *answer) {
    cJSON *problems = settings->problem_count == 0 ? NULL : cJSON_AddArrayToObject(answer, "problems");
    if (settings->problem_count > 0 && problems == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    for (size_t index = 0; index < settings->problem_count; index++) {
        cJSON *problem = cJSON_CreateString(settings->problems[index]);
        if (!cJSON_AddItemToArray(problems, problem)) {
            cJSON_Delete(problem);
            return SPISOR_OUT_OF_MEMORY;
        }
    }
    return SPISOR_OK;
}

static spisor_status add_items(const provider_hooks *hooks, const endpoint_list *endpoints, cJSON *answer,
                               spisor_refusal *refusal) {
    cJSON *items = cJSON_AddArrayToObject(answer, "items");
    spisor_status status = items == NULL ? SPISOR_OUT_OF_MEMORY : SPISOR_OK;
    for (size_t index = 0; status == SPISOR_OK && index < endpoints->count; index++) {
        status = add_endpoint(hooks, &endpoints->items[index], items, refusal);
    }
    return status == SPISOR_OK ? noted_keys_list(hooks, endpoints, add_unused_key, items, refusal) : status;
}

spisor_status endpoint_items_list(const provider_hooks *hooks, cJSON *answer, spisor_refusal *refusal) {
    provider_settings settings;
    spisor_status status = provider_settings_read(&hooks->settings, hooks->http, &settings, refusal);
    if (status == SPISOR_OK && !add_text(answer, "provider", CATALOG_PROVIDER_NAME)) {
        status = SPISOR_OUT_OF_MEMORY;
    }
    if (status == SPISOR_OK) {
        status = add_items(hooks, &settings.endpoints, answer, refusal);
    }
    if (status == SPISOR_OK) {
        status = add_served(&settings.endpoints, answer);
    }
    if (status == SPISOR_OK) {
        status = add_problems(&settings, answer);
    }
    provider_settings_release(&settings);
    return status;
}
