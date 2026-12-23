#include "plugin_keys.h"

#include <string.h>

#include "cJSON.h"
#include "endpoint_items.h"
#include "endpoint_keys.h"
#include "endpoint_rules.h"
#include "noted_keys.h"
#include "spisor/allocation.h"
#include "spisor/json_value.h"
#include "text.h"

/** What an answer's release frees: the tree its result is, or the reason it failed with. */
typedef struct answered {
    spisor_value_tree tree;
    char *reason;
} answered;

typedef spisor_status (*keys_step)(const custom_provider *provider, const weivel_standard_value *arguments,
                                   cJSON *answer, spisor_refusal *refusal);

static void release_answered(void *data, weivel_c_operation_answer *answer) {
    answered *held = data;
    spisor_value_release(&held->tree);
    spisor_memory_release(held->reason);
    spisor_memory_release(held);
    answer->reason = NULL;
    memset(&answer->result, 0, sizeof answer->result);
}

static weivel_c_status answer_out_of_memory(weivel_c_operation_answer *answer) {
    answer->reason = "out of memory";
    return WEIVEL_C_STATUS_OUT_OF_MEMORY;
}

static weivel_c_status answer_with(weivel_c_operation_answer *answer, answered *held, spisor_status status) {
    answer->release = release_answered;
    answer->release_data = held;
    if (status == SPISOR_OK) {
        memcpy(&answer->result, &held->tree.root, sizeof answer->result);
        return WEIVEL_C_STATUS_OK;
    }
    answer->reason = held->reason;
    return WEIVEL_C_STATUS_FAILED;
}

/** The refusal's detail and what repairs it as one line, freed by the caller. */
static char *reason_of(const spisor_refusal *refusal) {
    const char *detail = refusal->detail == NULL ? "the call was refused" : refusal->detail;
    return refusal->fix == NULL ? spisor_memory_duplicate_text(detail)
                                : text_joined(detail, ": ", refusal->fix, NULL);
}

/** Runs the step unless the provider was ended. */
static spisor_status enter_step(const custom_provider *provider, keys_step step,
                                const weivel_standard_value *arguments, cJSON *answer, spisor_refusal *refusal) {
    if (!custom_provider_enter(provider)) {
        return spisor_refuse(refusal, PROVIDER_STOPPED_MESSAGE, NULL);
    }
    spisor_status status = step(provider, arguments, answer, refusal);
    custom_provider_leave(provider);
    return status;
}

/** Runs the step and keeps its answer or its reason in `held`; OUT_OF_MEMORY when neither could be kept. */
static spisor_status run_step(const custom_provider *provider, keys_step step,
                              const weivel_standard_value *arguments, answered *held) {
    cJSON *answer = cJSON_CreateObject();
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    spisor_status status = answer == NULL ? SPISOR_OUT_OF_MEMORY
                                          : enter_step(provider, step, arguments, answer, &refusal);
    if (status == SPISOR_OK) {
        status = spisor_value_of_json(answer, &held->tree);
    } else if (status != SPISOR_OUT_OF_MEMORY) {
        held->reason = reason_of(&refusal);
        status = held->reason == NULL ? SPISOR_OUT_OF_MEMORY : status;
    }
    spisor_refusal_release(&refusal);
    cJSON_Delete(answer);
    return status;
}

static weivel_c_status answered_by(const plugin_keys *keys, keys_step step, const weivel_standard_value *arguments,
                                   weivel_c_operation_answer *answer) {
    answered *held = spisor_memory_allocate_zeroed(1, sizeof *held);
    if (held == NULL) {
        return answer_out_of_memory(answer);
    }
    held->tree.size = (uint32_t)sizeof held->tree;
    spisor_status status = run_step(keys->provider, step, arguments, held);
    if (status == SPISOR_OUT_OF_MEMORY) {
        spisor_memory_release(held);
        return answer_out_of_memory(answer);
    }
    return answer_with(answer, held, status);
}

static const char *text_argument(const weivel_standard_value *arguments, const char *name) {
    for (size_t index = 0; arguments != NULL && arguments->kind == WEIVEL_STANDARD_VALUE_RECORD &&
                           index < arguments->count;
         index++) {
        const weivel_standard_entry *entry = &arguments->entries[index];
        if (strcmp(entry->key, name) == 0 && entry->value.kind == WEIVEL_STANDARD_VALUE_TEXT) {
            return entry->value.text;
        }
    }
    return NULL;
}

static spisor_status say_has_key(cJSON *answer, const char *id, int has_key) {
    return cJSON_AddStringToObject(answer, "endpoint", id) != NULL &&
                   cJSON_AddBoolToObject(answer, "hasKey", has_key) != NULL
               ? SPISOR_OK
               : SPISOR_OUT_OF_MEMORY;
}

#define REPAIR_FIX "repair the endpoints setting, then set the key again"
/** For an endpoint being added, which nothing keeps once this refuses it. */
#define CORRECT_FIX "correct it and send it again, since nothing was saved"

static spisor_status refuse_endpoint(const char *id, const endpoint *found, const char *fix, spisor_refusal *refusal) {
    char *detail = found == NULL
                       ? text_joined("the endpoints setting holds no endpoint called ", id, NULL)
                       : text_joined("the endpoint ", id, " cannot be used: ", found->problem, NULL);
    spisor_status status =
        detail == NULL ? SPISOR_OUT_OF_MEMORY
                       : spisor_refuse(refusal, detail, fix);
    spisor_memory_release(detail);
    return status;
}

/**
 * Forgets the cooldown of the key that was there before.
 *
 * @implNote Once the secrets hold the change, and the lock not held over them, since the host may ask the user there: a
 * request on the key before it is told apart by the time this marks.
 */
static spisor_status renew_accounts(const custom_provider *provider, const char *id, spisor_refusal *refusal) {
    const provider_hooks *hooks = &provider->hooks;
    const lock_waiter waiter = custom_provider_waiter(provider);
    patient_lock *lock = NULL;
    spisor_status status = endpoint_accounts_lock(&hooks->accounts, id, &waiter, &lock, refusal);
    if (status == SPISOR_OK) {
        status = endpoint_accounts_renew(&hooks->accounts, id, hooks->now(), refusal);
    }
    patient_lock_release(lock);
    return status;
}

/**
 * @implNote Renewed before the secret too, so an action killed between the two leaves the new key without the cooldown
 * of the old one.
 */
static spisor_status replace_key(const custom_provider *provider, const endpoint *found, const char *key,
                                 spisor_refusal *refusal) {
    spisor_status status = renew_accounts(provider, found->id, refusal);
    if (status == SPISOR_OK) {
        status = endpoint_key_store(provider->hooks.secrets, found, key, refusal);
    }
    return status == SPISOR_OK ? renew_accounts(provider, found->id, refusal) : status;
}

static spisor_status drop_key(const custom_provider *provider, const char *id, spisor_refusal *refusal) {
    spisor_status status = endpoint_key_remove(provider->hooks.secrets, id, refusal);
    return status == SPISOR_OK ? renew_accounts(provider, id, refusal) : status;
}

static int add_warning(const endpoint *item, cJSON *shown) {
    const char *warning = endpoint_warning(item);
    return warning == NULL || cJSON_AddStringToObject(shown, "warning", warning) != NULL;
}

static spisor_status say_key_is_set(const endpoint *item, cJSON *answer) {
    spisor_status status = say_has_key(answer, item->id, 1);
    return status == SPISOR_OK && !add_warning(item, answer) ? SPISOR_OUT_OF_MEMORY : status;
}

/** Stores the key of the endpoint `id`, which the settings must hold as a usable one, noted first; else refuses with fix. */
static spisor_status store_key(const custom_provider *provider, const char *id, const char *key, const char *fix,
                               cJSON *answer, spisor_refusal *refusal) {
    const provider_hooks *hooks = &provider->hooks;
    provider_settings settings;
    spisor_status status = provider_settings_read(&hooks->settings, hooks->http, &settings, refusal);
    if (status == SPISOR_OK) {
        const endpoint *found = endpoint_named(&settings.endpoints, id);
        status = found == NULL || found->problem != NULL ? refuse_endpoint(id, found, fix, refusal)
                                                         : noted_keys_add(hooks, id, refusal);
        if (status == SPISOR_OK) {
            status = replace_key(provider, found, key, refusal);
        }
        status = status == SPISOR_OK ? say_key_is_set(found, answer) : status;
    }
    provider_settings_release(&settings);
    return status;
}

static spisor_status set_key(const custom_provider *provider, const weivel_standard_value *arguments, cJSON *answer,
                             spisor_refusal *refusal) {
    const char *id = text_argument(arguments, "endpoint");
    const char *key = text_argument(arguments, "key");
    if (id == NULL || key == NULL) {
        return spisor_refuse(refusal, "set-key needs an endpoint and a key",
                             "pass --input endpoint=<id>, and type the key when asked or write it to the command's "
                             "standard input");
    }
    int is_added = text_argument(arguments, "baseUrl") != NULL;
    return store_key(provider, id, key, is_added ? CORRECT_FIX : REPAIR_FIX, answer, refusal);
}

static spisor_status needs_an_endpoint(const char *action, spisor_refusal *refusal) {
    char *detail = text_joined(action, " needs an endpoint's id", NULL);
    spisor_status status =
        detail == NULL ? SPISOR_OUT_OF_MEMORY : spisor_refuse(refusal, detail, "pass --input endpoint=<id>");
    spisor_memory_release(detail);
    return status;
}

static spisor_status remove_key(const custom_provider *provider, const weivel_standard_value *arguments, cJSON *answer,
                                spisor_refusal *refusal) {
    const char *id = text_argument(arguments, "endpoint");
    if (id == NULL || !text_is_name(id)) {
        return needs_an_endpoint("remove-key", refusal);
    }
    spisor_status status = drop_key(provider, id, refusal);
    if (status == SPISOR_OK) {
        status = noted_keys_drop(&provider->hooks, id, refusal);
    }
    return status == SPISOR_OK ? say_has_key(answer, id, 0) : status;
}

static spisor_status say_endpoint(cJSON *answer, const char *id) {
    return cJSON_AddStringToObject(answer, "endpoint", id) != NULL ? SPISOR_OK : SPISOR_OUT_OF_MEMORY;
}

static spisor_status mark_paused(const custom_provider *provider, const char *id, int paused,
                                 spisor_refusal *refusal) {
    const lock_waiter waiter = custom_provider_waiter(provider);
    patient_lock *lock = NULL;
    spisor_status status = endpoint_accounts_lock(&provider->hooks.accounts, id, &waiter, &lock, refusal);
    if (status == SPISOR_OK) {
        status = endpoint_accounts_pause(&provider->hooks.accounts, id, paused, refusal);
    }
    patient_lock_release(lock);
    return status;
}

/** Pauses or resumes an endpoint the settings hold, a skipped one too. */
static spisor_status change_paused(const custom_provider *provider, const weivel_standard_value *arguments, int paused,
                                   cJSON *answer, spisor_refusal *refusal) {
    const provider_hooks *hooks = &provider->hooks;
    const char *id = text_argument(arguments, "endpoint");
    provider_settings settings;
    if (id == NULL || !text_is_name(id)) {
        return needs_an_endpoint(paused ? "pause" : "resume", refusal);
    }
    spisor_status status = provider_settings_read(&hooks->settings, hooks->http, &settings, refusal);
    if (status == SPISOR_OK) {
        status = endpoint_named(&settings.endpoints, id) == NULL ? refuse_endpoint(id, NULL, REPAIR_FIX, refusal)
                                                                 : mark_paused(provider, id, paused, refusal);
    }
    provider_settings_release(&settings);
    return status == SPISOR_OK ? say_endpoint(answer, id) : status;
}

static spisor_status pause_endpoint(const custom_provider *provider, const weivel_standard_value *arguments,
                                    cJSON *answer, spisor_refusal *refusal) {
    return change_paused(provider, arguments, 1, answer, refusal);
}

static spisor_status resume_endpoint(const custom_provider *provider, const weivel_standard_value *arguments,
                                     cJSON *answer, spisor_refusal *refusal) {
    return change_paused(provider, arguments, 0, answer, refusal);
}

/** Forgets how an endpoint that left the settings stood, so one added under its name later starts anew. */
static spisor_status forget_endpoint(const custom_provider *provider, const weivel_standard_value *arguments,
                                     cJSON *answer, spisor_refusal *refusal) {
    const char *id = text_argument(arguments, "endpoint");
    if (id == NULL || !text_is_name(id)) {
        return needs_an_endpoint("remove", refusal);
    }
    spisor_status status = mark_paused(provider, id, 0, refusal);
    if (status == SPISOR_OK) {
        status = renew_accounts(provider, id, refusal);
    }
    return status == SPISOR_OK ? say_endpoint(answer, id) : status;
}

static spisor_status list_endpoints(const custom_provider *provider, const weivel_standard_value *arguments,
                                    cJSON *answer, spisor_refusal *refusal) {
    (void)arguments;
    return endpoint_items_list(&provider->hooks, answer, refusal);
}

static weivel_c_status set(void *data, const weivel_standard_value *arguments, weivel_c_operation_answer *answer) {
    return answered_by(data, set_key, arguments, answer);
}

static weivel_c_status drop(void *data, const weivel_standard_value *arguments, weivel_c_operation_answer *answer) {
    return answered_by(data, remove_key, arguments, answer);
}

static weivel_c_status list(void *data, const weivel_standard_value *arguments, weivel_c_operation_answer *answer) {
    return answered_by(data, list_endpoints, arguments, answer);
}

static weivel_c_status pause_one(void *data, const weivel_standard_value *arguments, weivel_c_operation_answer *answer) {
    return answered_by(data, pause_endpoint, arguments, answer);
}

static weivel_c_status resume(void *data, const weivel_standard_value *arguments, weivel_c_operation_answer *answer) {
    return answered_by(data, resume_endpoint, arguments, answer);
}

static weivel_c_status forget(void *data, const weivel_standard_value *arguments, weivel_c_operation_answer *answer) {
    return answered_by(data, forget_endpoint, arguments, answer);
}

void plugin_keys_describe(plugin_keys *keys, const custom_provider *provider) {
    static const char *const NAMES[PLUGIN_KEYS_COUNT] = {"set",   "remove", "list",
                                                         "pause", "resume", "forget"};
    static const weivel_c_operation_function CALLS[PLUGIN_KEYS_COUNT] = {set,       drop,   list,
                                                                          pause_one, resume, forget};
    keys->provider = provider;
    for (size_t index = 0; index < PLUGIN_KEYS_COUNT; index++) {
        keys->operations[index].size = (uint32_t)sizeof keys->operations[index];
        keys->operations[index].name = NAMES[index];
        keys->operations[index].call = CALLS[index];
        keys->operations[index].data = keys;
        keys->listed[index] = &keys->operations[index];
    }
    keys->methods.size = (uint32_t)sizeof keys->methods;
    keys->methods.operations = keys->listed;
    keys->methods.count = PLUGIN_KEYS_COUNT;
}
