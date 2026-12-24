#include "account_actions.h"

#include <string.h>

#include "account_terms.h"
#include "endpoint_keys.h"
#include "endpoint_rules.h"
#include "keyed_accounts.h"
#include "spisor/allocation.h"
#include "text.h"

#define REPAIR_FIX "repair the endpoints setting, then set the key again"
/** For an endpoint being added, which nothing keeps once this refuses it. */
#define CORRECT_FIX "correct it and send it again, since nothing was saved"
#define REPLACED_KEY "It replaces the key that was kept from before."
#define UNCHECKED_KEY "The key is not checked yet: the first prompt will show whether it is right."
#define MOST_NAME_BYTES 64
#define FEWEST_KEY_BYTES 20
#define PATIENCE_MILLISECONDS 5000
#define DIGITS "0123456789"
#define LETTERS "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ"

/** One action under way: the endpoint it is on, its settings, its accounts with their keys, and the lock it holds. */
typedef struct account_action {
    const custom_provider *provider;
    const account_request *request;
    provider_settings settings;
    const endpoint *item;
    keyed_accounts accounts;
    patient_lock *lock;
} account_action;

static spisor_status refuse_with(spisor_refusal *refusal, char *detail, const char *fix) {
    spisor_status status = detail == NULL ? SPISOR_OUT_OF_MEMORY : spisor_refuse(refusal, detail, fix);
    spisor_memory_release(detail);
    return status;
}

static spisor_status refuse_endpoint(const account_request *request, const endpoint *found, spisor_refusal *refusal) {
    char *detail = found == NULL
                       ? text_joined("the endpoints setting holds no provider called ", request->endpoint, NULL)
                       : text_joined("the provider ", request->endpoint, " cannot be used: ", found->problem, NULL);
    return refuse_with(refusal, detail, request->base_url != NULL ? CORRECT_FIX : REPAIR_FIX);
}

/** What is done to an account while its endpoint's lock is held. */
typedef spisor_status (*locked_change)(const endpoint_accounts *accounts, const char *id, const char *account, double now,
                                       spisor_refusal *refusal);

static spisor_status change_locked(const custom_provider *provider, const char *id, const char *account,
                                   locked_change change, spisor_refusal *refusal) {
    const provider_hooks *hooks = &provider->hooks;
    const lock_waiter waiter = custom_provider_waiter(provider);
    patient_lock *lock = NULL;
    spisor_status status = endpoint_accounts_lock(&hooks->accounts, id, &waiter, &lock, refusal);
    if (status == SPISOR_OK) {
        status = change(&hooks->accounts, id, account, hooks->now(), refusal);
    }
    patient_lock_release(lock);
    return status;
}

static spisor_status mend(const endpoint_accounts *accounts, const char *id, const char *account, double now,
                          spisor_refusal *refusal) {
    (void)account;
    (void)now;
    return endpoint_accounts_mend(accounts, id, refusal);
}

/** How long an action waits for another one: until the provider ends or its user would think that nothing happens. */
typedef struct action_wait {
    const custom_provider *provider;
    double began;
} action_wait;

static int is_over(const void *data) {
    const action_wait *wait = data;
    const lock_waiter ending = custom_provider_waiter(wait->provider);
    return ending.is_over(ending.data) || wait->provider->hooks.now() - wait->began >= PATIENCE_MILLISECONDS;
}

/**
 * Has every other action on the endpoint wait, and mends its accounts' list when it is damaged, which nothing else can.
 *
 * @implNote The other one may wait for its user to unlock the secrets, so this one says after a while what it waits for.
 */
static spisor_status lock_actions(const custom_provider *provider, const char *id, patient_lock **lock, spisor_refusal *refusal) {
    const action_wait wait = {provider, provider->hooks.now()};
    const lock_waiter waiter = {is_over, &wait};
    spisor_status status = endpoint_actions_lock(&provider->hooks.accounts, id, &waiter, lock, refusal);
    return status == SPISOR_OK ? change_locked(provider, id, NULL, mend, refusal) : status;
}

/** Reads the usable endpoint the request names and, no other action on it meanwhile, its accounts; ended with end_action whatever it answers. */
static spisor_status begin_action(account_action *action, const custom_provider *provider, const account_request *request,
                                  spisor_refusal *refusal) {
    const provider_hooks *hooks = &provider->hooks;
    memset(action, 0, sizeof *action);
    action->provider = provider;
    action->request = request;
    spisor_status status = provider_settings_read(&hooks->settings, hooks->http, &action->settings, refusal);
    if (status != SPISOR_OK) {
        return status;
    }
    action->item = endpoint_named(&action->settings.endpoints, action->request->endpoint);
    if (action->item == NULL || action->item->problem != NULL) {
        return refuse_endpoint(action->request, action->item, refusal);
    }
    status = lock_actions(provider, action->item->id, &action->lock, refusal);
    return status == SPISOR_OK ? keyed_accounts_of(hooks, action->item, &action->accounts, refusal) : status;
}

static void end_action(account_action *action) {
    patient_lock_release(action->lock);
    keyed_accounts_free(&action->accounts);
    provider_settings_release(&action->settings);
}

/** `1 (main), 2 (work)`, freed by the caller; NULL out of memory. */
static char *all_told(const endpoint_account_list *list) {
    char *told = spisor_memory_duplicate_text("");
    for (size_t index = 0; told != NULL && index < list->count; index++) {
        const endpoint_account *account = &list->items[index];
        const char *between = index == 0 ? "" : ", ";
        char *longer = account->name == NULL
                           ? text_joined(told, between, account->id, NULL)
                           : text_joined(told, between, account->id, " (", account->name, ")", NULL);
        spisor_memory_release(told);
        told = longer;
    }
    return told;
}

static spisor_status ask_which(const endpoint_account_list *list, cJSON *answer) {
    char *told = all_told(list);
    char *say = told == NULL ? NULL : text_joined("Which account? Type its number: ", told, NULL);
    cJSON *ask = say == NULL ? NULL : cJSON_AddObjectToObject(answer, "ask");
    int asked = ask != NULL && cJSON_AddStringToObject(ask, "input", "account") != NULL &&
                cJSON_AddStringToObject(ask, "say", say) != NULL;
    spisor_memory_release(say);
    spisor_memory_release(told);
    return asked ? SPISOR_OK : SPISOR_OUT_OF_MEMORY;
}

static spisor_status refuse_unknown_account(const endpoint_account_list *list, const char *account, spisor_refusal *refusal) {
    char *told = all_told(list);
    char *detail = told == NULL ? NULL
                                : text_joined("the provider has no account ", account, ", its accounts are ", told, NULL);
    spisor_memory_release(told);
    return refuse_with(refusal, detail, "name one of them by its number or its name");
}

static const endpoint_account *account_called(const endpoint_account_list *list, const char *called) {
    const endpoint_account *found = endpoint_accounts_find(list, called);
    for (size_t index = 0; found == NULL && index < list->count; index++) {
        const char *name = list->items[index].name;
        found = name != NULL && text_equals_ignoring_case(name, called) ? &list->items[index] : NULL;
    }
    return found;
}

/** Whether a run of letters and digits, both in it, is longer than any word. */
static int holds_long_run(const char *text) {
    while (*text != '\0') {
        size_t length = strspn(text, LETTERS DIGITS);
        if (length >= FEWEST_KEY_BYTES && strcspn(text, DIGITS) < length && strcspn(text, LETTERS) < length) {
            return 1;
        }
        text += length > 0 ? length : 1;
    }
    return 0;
}

/** Whether the text has the form of a key, which a user may have pasted into the field beside the key's, or is `key` itself. */
static int looks_like_key(const char *text, const char *key) {
    static const char *const BEGINNINGS[] = {"sk-", "gsk_", "AIza"};
    for (size_t index = 0; index < sizeof BEGINNINGS / sizeof BEGINNINGS[0]; index++) {
        if (strncmp(text, BEGINNINGS[index], strlen(BEGINNINGS[index])) == 0) {
            return 1;
        }
    }
    return (key != NULL && strcmp(text, key) == 0) || holds_long_run(text);
}

/** The account the request is on, into `*chosen`, left NULL with the question in `answer` when it may be any of several. */
static spisor_status choose(const account_request *request, const endpoint_account_list *list, const endpoint_account **chosen,
                            cJSON *answer, spisor_refusal *refusal) {
    *chosen = NULL;
    if (request->account != NULL && request->account[0] != '\0') {
        *chosen = account_called(list, request->account);
        if (*chosen == NULL && looks_like_key(request->account, request->key)) {
            return spisor_refuse(refusal, "what was given as the account looks like a key", "name the account by its number");
        }
        return *chosen == NULL ? refuse_unknown_account(list, request->account, refusal) : SPISOR_OK;
    }
    if (list->count > 1 && request->base_url == NULL) {
        return ask_which(list, answer);
    }
    *chosen = &list->items[0];
    return SPISOR_OK;
}

/** Forgets the account and the note of its key. */
static spisor_status drop_account(const endpoint_accounts *accounts, const char *id, const char *account, double now,
                                  spisor_refusal *refusal) {
    (void)now;
    spisor_status status = account_notes_drop(accounts, id, account, refusal);
    return status == SPISOR_OK ? endpoint_accounts_remove(accounts, id, account, refusal) : status;
}

static spisor_status note_key(const endpoint_accounts *accounts, const char *id, const char *account, double now,
                              spisor_refusal *refusal) {
    (void)now;
    return account_notes_add(accounts, id, account, refusal);
}

/**
 * Stores the key between two renewals, so an action killed in between leaves the new key without the cooldown of the old one.
 *
 * @implNote The lock is not held over the secrets, since the host may ask the user there: a request on the key before it is
 * told apart by the time the renewal marks.
 */
static spisor_status replace_key(const account_action *action, const char *account, spisor_refusal *refusal) {
    const custom_provider *provider = action->provider;
    const char *id = action->item->id;
    spisor_status status = change_locked(provider, id, account, endpoint_accounts_renew, refusal);
    if (status == SPISOR_OK) {
        status = endpoint_key_store(provider->hooks.secrets, action->item, account, action->request->key, refusal);
    }
    return status == SPISOR_OK ? change_locked(provider, id, account, endpoint_accounts_renew, refusal) : status;
}

static spisor_status refuse_known_key(const endpoint_account *holder, spisor_refusal *refusal) {
    char *told = account_told(holder);
    char *detail = told == NULL ? NULL : text_joined("this is the key ", told, " already has, so nothing was saved", NULL);
    spisor_memory_release(told);
    return refuse_with(refusal, detail, "give the key of another account: a key has one limit, however often it is entered");
}

/** Refuses the request's key when an account other than `meant`, NULL for a new one, has it. */
static spisor_status check_key_is_new(const account_action *action, const endpoint_account *meant, spisor_refusal *refusal) {
    const endpoint_account_list *list = &action->accounts.list;
    spisor_status status = SPISOR_OK;
    for (size_t index = 0; status == SPISOR_OK && index < list->count; index++) {
        char *key = NULL;
        if (&list->items[index] == meant || !action->accounts.has_key[index]) {
            continue;
        }
        status = endpoint_key_read(action->provider->hooks.secrets, action->item, list->items[index].id, &key, refusal);
        if (status == SPISOR_OK && strcmp(key, action->request->key) == 0) {
            status = refuse_known_key(&list->items[index], refusal);
        }
        endpoint_key_release(key);
        status = status == SPISOR_NONE ? SPISOR_OK : status;
    }
    return status;
}

static spisor_status say_has_key(cJSON *answer, const char *id, int has_key) {
    return cJSON_AddStringToObject(answer, "endpoint", id) != NULL &&
                   cJSON_AddBoolToObject(answer, "hasKey", has_key) != NULL
               ? SPISOR_OK
               : SPISOR_OUT_OF_MEMORY;
}

static spisor_status say_key_is_set(const endpoint *item, cJSON *answer) {
    const char *warning = endpoint_warning(item);
    spisor_status status = say_has_key(answer, item->id, 1);
    return status == SPISOR_OK && warning != NULL && cJSON_AddStringToObject(answer, "warning", warning) == NULL
               ? SPISOR_OUT_OF_MEMORY
               : status;
}

/** Stores the key of the account the user chose, noted first; asks when it may be any of several. */
static spisor_status set_chosen(const account_action *action, cJSON *answer, spisor_refusal *refusal) {
    const endpoint_account *chosen = NULL;
    spisor_status status = choose(action->request, &action->accounts.list, &chosen, answer, refusal);
    if (status != SPISOR_OK || chosen == NULL) {
        return status;
    }
    status = check_key_is_new(action, chosen, refusal);
    if (status == SPISOR_OK) {
        status = change_locked(action->provider, action->item->id, chosen->id, note_key, refusal);
    }
    if (status == SPISOR_OK) {
        status = replace_key(action, chosen->id, refusal);
    }
    return status == SPISOR_OK ? say_key_is_set(action->item, answer) : status;
}

spisor_status account_check_address(const account_request *request, const endpoint *found, spisor_refusal *refusal) {
    if (request->base_url == NULL || strcmp(request->base_url, found->base_url) == 0) {
        return SPISOR_OK;
    }
    char *detail = text_joined(request->endpoint, " stands for another address by now, so the key was sent nowhere", NULL);
    return refuse_with(refusal, detail, "another window may be adding one of that name, so try again in a moment");
}

/** Says of a key just stored that it replaced one, and that nobody told yet whether it is right unless its service did. */
static spisor_status say_of_first(const endpoint *item, const char *given, int replaces, cJSON *answer) {
    int is_known = given == NULL || *given == '\0' || service_checks_keys(item->service);
    if (is_known && !replaces) {
        return SPISOR_OK;
    }
    char *said = text_joined(replaces ? REPLACED_KEY : "", replaces && !is_known ? " " : "", is_known ? "" : UNCHECKED_KEY, NULL);
    int whole = said != NULL && cJSON_AddStringToObject(answer, "said", said) != NULL;
    spisor_memory_release(said);
    return whole ? SPISOR_OK : SPISOR_OUT_OF_MEMORY;
}

/** Whether a key of an endpoint of that name and address was kept when it was removed. */
static int has_kept_key(const keyed_accounts *accounts) {
    for (size_t index = 0; index < accounts->list.count; index++) {
        if (accounts->has_key[index] == KEY_THERE) {
            return 1;
        }
    }
    return 0;
}

/** Sets the first key of an endpoint added just now, once its user agreed to what the terms say of one more. */
static spisor_status set_first(const account_action *action, account_request *chosen, cJSON *answer,
                               spisor_refusal *refusal) {
    const char *given = chosen->key;
    const int replaces = has_kept_key(&action->accounts);
    int asks = 0;
    spisor_status status = account_check_address(chosen, action->item, refusal);
    if (status == SPISOR_OK) {
        status = endpoint_key_choose(action->item, given, &chosen->key, refusal);
    }
    if (status == SPISOR_OK && !chosen->is_agreed && !replaces) {
        status = account_terms_ask(action->provider, &action->settings.endpoints, action->item, answer, &asks, refusal);
    }
    if (status != SPISOR_OK || asks) {
        return status;
    }
    status = set_chosen(action, answer, refusal);
    return status == SPISOR_OK ? say_of_first(action->item, given, replaces, answer) : status;
}

spisor_status account_set_key(const custom_provider *provider, const account_request *request, cJSON *answer,
                              spisor_refusal *refusal) {
    account_action action;
    account_request chosen = *request;
    spisor_status status = begin_action(&action, provider, &chosen, refusal);
    if (status == SPISOR_OK) {
        status = request->base_url != NULL ? set_first(&action, &chosen, answer, refusal)
                                          : set_chosen(&action, answer, refusal);
    }
    end_action(&action);
    return status;
}

static int holds_control(const char *text) {
    for (; *text != '\0'; text++) {
        if ((unsigned char)*text < ' ' || *text == 0x7f) {
            return 1;
        }
    }
    return 0;
}

/** Refuses a name no list could show, that reads as an account's number or that another account has; none is fine. */
static spisor_status check_name(const endpoint_account_list *list, const account_request *request, spisor_refusal *refusal) {
    const char *name = request->name;
    if (name == NULL || name[0] == '\0') {
        return SPISOR_OK;
    }
    if (strlen(name) > MOST_NAME_BYTES || holds_control(name)) {
        return spisor_refuse(refusal, "the account's name is too long or holds a line break",
                             "give it a short name such as work, or leave it out");
    }
    if (looks_like_key(name, request->key)) {
        return spisor_refuse(refusal, "what was given as the account's name looks like a key, so nothing was saved",
                             "give the key in its own field, and a short name such as work, or none");
    }
    if (strspn(name, DIGITS) == strlen(name)) {
        return spisor_refuse(refusal, "the account's name is a number, which its accounts are counted by",
                             "give it a name such as work, or leave it out");
    }
    return account_called(list, name) == NULL
               ? SPISOR_OK
               : spisor_refuse(refusal, "another account of this provider has that name", "give it a name of its own");
}

static spisor_status add_record(const account_action *action, char account[ENDPOINT_ACCOUNT_BYTES], spisor_refusal *refusal) {
    const provider_hooks *hooks = &action->provider->hooks;
    const char *id = action->item->id;
    const endpoint_account_list *list = &action->accounts.list;
    const lock_waiter waiter = custom_provider_waiter(action->provider);
    int is_first_free = list->count == 1 && !action->accounts.has_key[0] &&
                        strcmp(list->items[0].id, ENDPOINT_FIRST_ACCOUNT) == 0;
    patient_lock *lock = NULL;
    spisor_status status = endpoint_accounts_lock(&hooks->accounts, id, &waiter, &lock, refusal);
    if (status == SPISOR_OK) {
        status = endpoint_accounts_add(&hooks->accounts, id, action->request->name, is_first_free, hooks->now(), account,
                                       refusal);
    }
    if (status == SPISOR_OK) {
        status = account_notes_add(&hooks->accounts, id, account, refusal);
    }
    patient_lock_release(lock);
    return status;
}

/** Deletes the key before the account, so a key the secrets would not give up is still listed. */
static spisor_status remove_one(const custom_provider *provider, const char *id, const char *account, spisor_refusal *refusal) {
    spisor_status status = endpoint_key_remove(provider->hooks.secrets, id, account, refusal);
    return status == SPISOR_OK ? change_locked(provider, id, account, drop_account, refusal) : status;
}

/** Adds the account with its key, taking both back when either cannot be kept, whose refusal is the one that is told. */
static spisor_status add_with_key(const account_action *action, cJSON *answer, spisor_refusal *refusal) {
    char account[ENDPOINT_ACCOUNT_BYTES] = "";
    spisor_status status = add_record(action, account, refusal);
    if (status == SPISOR_OK) {
        status = replace_key(action, account, refusal);
    }
    if (status != SPISOR_OK && account[0] != '\0') {
        spisor_refusal unheard = SPISOR_INIT(spisor_refusal);
        remove_one(action->provider, action->item->id, account, &unheard);
        spisor_refusal_release(&unheard);
    }
    if (status != SPISOR_OK) {
        return status;
    }
    return cJSON_AddStringToObject(answer, "account", account) == NULL ? SPISOR_OUT_OF_MEMORY
                                                                       : say_key_is_set(action->item, answer);
}

static spisor_status add_checked(const account_action *action, cJSON *answer, spisor_refusal *refusal) {
    spisor_status status = check_name(&action->accounts.list, action->request, refusal);
    if (status == SPISOR_OK) {
        status = check_key_is_new(action, NULL, refusal);
    }
    int asks = 0;
    if (status == SPISOR_OK && !action->request->is_agreed) {
        status = account_terms_ask(action->provider, &action->settings.endpoints, action->item, answer, &asks, refusal);
    }
    return status == SPISOR_OK && !asks ? add_with_key(action, answer, refusal) : status;
}

spisor_status account_add(const custom_provider *provider, const account_request *request, cJSON *answer,
                          spisor_refusal *refusal) {
    account_action action;
    spisor_status status = begin_action(&action, provider, request, refusal);
    if (status == SPISOR_OK) {
        status = add_checked(&action, answer, refusal);
    }
    end_action(&action);
    return status;
}

static spisor_status remove_chosen(const custom_provider *provider, const account_request *request,
                                   const keyed_accounts *accounts, cJSON *answer, spisor_refusal *refusal) {
    const endpoint_account *chosen = NULL;
    spisor_status status = choose(request, &accounts->list, &chosen, answer, refusal);
    if (status != SPISOR_OK || chosen == NULL) {
        return status;
    }
    size_t left = keyed_accounts_count(accounts) - (accounts->has_key[chosen - accounts->list.items] ? 1 : 0);
    status = remove_one(provider, request->endpoint, chosen->id, refusal);
    return status == SPISOR_OK ? say_has_key(answer, request->endpoint, left > 0) : status;
}

spisor_status account_remove(const custom_provider *provider, const account_request *request, cJSON *answer,
                             spisor_refusal *refusal) {
    keyed_accounts accounts;
    patient_lock *lock = NULL;
    spisor_status status = lock_actions(provider, request->endpoint, &lock, refusal);
    if (status == SPISOR_OK) {
        status = keyed_accounts_kept(&provider->hooks, request->endpoint, &accounts, refusal);
    }
    if (status == SPISOR_OK) {
        status = remove_chosen(provider, request, &accounts, answer, refusal);
        keyed_accounts_free(&accounts);
    }
    patient_lock_release(lock);
    return status;
}

static spisor_status put_first(const endpoint_accounts *accounts, const char *id, const char *account, double now,
                               spisor_refusal *refusal) {
    return endpoint_accounts_put_first(accounts, id, account, now, refusal);
}

spisor_status account_put_first(const custom_provider *provider, const account_request *request, cJSON *answer,
                                spisor_refusal *refusal) {
    account_action action;
    const endpoint_account *chosen = NULL;
    spisor_status status = begin_action(&action, provider, request, refusal);
    if (status == SPISOR_OK) {
        status = choose(request, &action.accounts.list, &chosen, answer, refusal);
    }
    if (status == SPISOR_OK && chosen != NULL) {
        status = change_locked(provider, request->endpoint, chosen->id, put_first, refusal);
        if (status == SPISOR_OK && cJSON_AddStringToObject(answer, "endpoint", request->endpoint) == NULL) {
            status = SPISOR_OUT_OF_MEMORY;
        }
    }
    end_action(&action);
    return status;
}

/** Does `each` to every account of the endpoint, or to those its store holds alone, no other action on it meanwhile. */
static spisor_status for_every_account(const custom_provider *provider, const char *id, int stored_only,
                                       spisor_status (*each)(const custom_provider *provider, const char *id,
                                                             const char *account, spisor_refusal *refusal),
                                       spisor_refusal *refusal) {
    const provider_hooks *hooks = &provider->hooks;
    endpoint_account_list list = {NULL, 0};
    patient_lock *lock = NULL;
    spisor_status status = lock_actions(provider, id, &lock, refusal);
    if (status == SPISOR_OK) {
        status = endpoint_accounts_list(&hooks->accounts, id, hooks->now(), &list, refusal);
    }
    for (size_t index = 0; status == SPISOR_OK && index < list.count; index++) {
        if (!stored_only || list.items[index].is_stored) {
            status = each(provider, id, list.items[index].id, refusal);
        }
    }
    endpoint_accounts_free(&list);
    patient_lock_release(lock);
    return status;
}

spisor_status account_remove_all(const custom_provider *provider, const char *endpoint, cJSON *answer,
                                 spisor_refusal *refusal) {
    spisor_status status = for_every_account(provider, endpoint, 0, remove_one, refusal);
    return status == SPISOR_OK ? say_has_key(answer, endpoint, 0) : status;
}

static spisor_status renew_one(const custom_provider *provider, const char *id, const char *account, spisor_refusal *refusal) {
    return change_locked(provider, id, account, endpoint_accounts_renew, refusal);
}

spisor_status account_try_again(const custom_provider *provider, const char *endpoint, spisor_refusal *refusal) {
    return for_every_account(provider, endpoint, 1, renew_one, refusal);
}
