#include "account_items.h"

#include <stdio.h>

#include "account_words.h"
#include "provider_rules.h"
#include "spisor/allocation.h"
#include "text.h"

#define REFUSED_BYTES 48
#define NO_CREDIT_STATUS 402

const item_words ITEM_PAUSED = {"paused", "paused", NULL};
static const item_words NEEDS_KEY = {"problem", "no key saved for this address", "set its key"};
static const item_words REFUSED_KEY = {"problem", NULL, "set a new key"};
static const item_words NO_CREDIT = {"problem", "the account has no credit left", "top it up at the vendor, then try again"};
static const item_words LIMITED = {"limited", NULL, NULL};
static const item_words KEY_SAVED = {"ready", "key saved", NULL};
static const item_words KEY_NOT_NEEDED = {"ready", "no key", NULL};
static const item_words KEY_MAYBE_FORGOTTEN = {"ready", "no key; if it was forgotten, set one", NULL};

int item_add_text(cJSON *shown, const char *name, const char *text) {
    return cJSON_AddStringToObject(shown, name, text) != NULL;
}

spisor_status item_say(cJSON *shown, item_words words) {
    int said = item_add_text(shown, "state", words.state) && (words.said == NULL || item_add_text(shown, "said", words.said)) &&
               (words.fix == NULL || item_add_text(shown, "fix", words.fix));
    return said ? SPISOR_OK : SPISOR_OUT_OF_MEMORY;
}

static spisor_status say_refused(cJSON *shown, uint32_t status) {
    char said[REFUSED_BYTES];
    item_words words = REFUSED_KEY;
    if (status == NO_CREDIT_STATUS) {
        return item_say(shown, NO_CREDIT);
    }
    snprintf(said, sizeof said, "the key was refused with %u", (unsigned)status);
    words.said = said;
    return item_say(shown, words);
}

static spisor_status say_limited(cJSON *shown, double until) {
    spisor_status status = item_say(shown, LIMITED);
    return status == SPISOR_OK && cJSON_AddNumberToObject(shown, "until", until) == NULL ? SPISOR_OUT_OF_MEMORY
                                                                                          : status;
}

/** What is said of an account nothing was refused to. */
static item_words words_of_key(const provider *item, account_key has_key) {
    if (has_key == KEY_THERE) {
        return KEY_SAVED;
    }
    return service_takes_no_key(item->service) || provider_warning(item) != NULL ? KEY_NOT_NEEDED : KEY_MAYBE_FORGOTTEN;
}

/** A key that is there, or not needed, and was not refused: which models it is limited for, and what others in the network can read of it. */
static spisor_status say_saved(cJSON *shown, const provider *item, const provider_account *account, account_key has_key,
                               const char *warning, double now) {
    item_words words = words_of_key(item, has_key);
    char *limits = account_model_limits_told(account, now);
    char *said = limits == NULL ? NULL
                                : text_joined(words.said, limits[0] == '\0' ? "" : ", ", limits, warning == NULL ? "" : ". ",
                                              warning == NULL ? "" : warning, NULL);
    words.said = said;
    spisor_status status = said == NULL ? SPISOR_OUT_OF_MEMORY : item_say(shown, words);
    spisor_memory_release(said);
    spisor_memory_release(limits);
    return status;
}

spisor_status account_item_say(const account_view *view, const provider_account *account, account_key has_key,
                               const char *warning, cJSON *shown) {
    if (view->is_paused) {
        return item_say(shown, ITEM_PAUSED);
    }
    if (!has_key) {
        return item_say(shown, NEEDS_KEY);
    }
    if (account->refused_status != 0) {
        return say_refused(shown, account->refused_status);
    }
    double until = account_limited_until(account, view->item);
    return until != 0 ? say_limited(shown, until) : say_saved(shown, view->item, account, has_key, warning, view->now);
}

int item_add_credential(cJSON *shown, account_key has_key) {
    static const char *const WORDS[] = {[KEY_MISSING] = "missing", [KEY_THERE] = "key", [KEY_NOT_GIVEN] = "none"};
    return item_add_text(shown, "credential", WORDS[has_key]);
}

/** The key of one account that has one, else what an account is sent without, else that all of them lack it. */
static account_key key_of_all(const keyed_accounts *accounts) {
    account_key best = KEY_MISSING;
    for (size_t index = 0; index < accounts->list.count && best != KEY_THERE; index++) {
        best = accounts->has_key[index] == KEY_MISSING ? best : accounts->has_key[index];
    }
    return best;
}

/** @implNote The provider's warning is said of the provider alone, or every row would repeat it. */
static spisor_status add_account(const account_view *view, const provider_account *account, account_key has_key,
                                 cJSON *listed) {
    cJSON *shown = cJSON_CreateObject();
    if (!cJSON_AddItemToArray(listed, shown)) {
        cJSON_Delete(shown);
        return SPISOR_OUT_OF_MEMORY;
    }
    char *label = account_told(account);
    int is_named = label != NULL && item_add_text(shown, "id", account->id);
    if (is_named) {
        label[0] = 'A';
        is_named = item_add_text(shown, "label", label);
    }
    spisor_memory_release(label);
    spisor_status status = is_named ? account_item_say(view, account, has_key, NULL, shown) : SPISOR_OUT_OF_MEMORY;
    return status == SPISOR_OK && !item_add_credential(shown, has_key) ? SPISOR_OUT_OF_MEMORY : status;
}

spisor_status account_items_add(const account_view *view, const keyed_accounts *accounts, cJSON *shown) {
    if (!item_add_credential(shown, key_of_all(accounts))) {
        return SPISOR_OUT_OF_MEMORY;
    }
    if (accounts->list.count == 1) {
        return SPISOR_OK;
    }
    cJSON *listed = cJSON_AddArrayToObject(shown, "accounts");
    spisor_status status = listed == NULL ? SPISOR_OUT_OF_MEMORY : SPISOR_OK;
    for (size_t index = 0; status == SPISOR_OK && index < accounts->list.count; index++) {
        status = add_account(view, &accounts->list.items[index], accounts->has_key[index], listed);
    }
    return status;
}
