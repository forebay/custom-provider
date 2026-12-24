#include "plugin_keys.h"

#include <string.h>

#include "account_actions.h"
#include "cJSON.h"
#include "provider_items.h"
#include "provider_pause.h"
#include "provider_rules.h"
#include "model_question.h"
#include "spisor/allocation.h"
#include "spisor/json_value.h"
#include "text.h"

/** What an answer's release frees: the tree its result is, or the reason it failed with. */
typedef struct answered {
    spisor_value_tree tree;
    char *reason;
} answered;

typedef spisor_status (*keys_step)(const custom_connector *connector, const weivel_standard_value *arguments,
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

/** Runs the step unless the connector was ended. */
static spisor_status enter_step(const custom_connector *connector, keys_step step,
                                const weivel_standard_value *arguments, cJSON *answer, spisor_refusal *refusal) {
    if (!custom_connector_enter(connector)) {
        return spisor_refuse(refusal, CONNECTOR_STOPPED_MESSAGE, NULL);
    }
    spisor_status status = step(connector, arguments, answer, refusal);
    custom_connector_leave(connector);
    return status;
}

/** Runs the step and keeps its answer or its reason in `held`; OUT_OF_MEMORY when neither could be kept. */
static spisor_status run_step(const custom_connector *connector, keys_step step,
                              const weivel_standard_value *arguments, answered *held) {
    cJSON *answer = cJSON_CreateObject();
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    spisor_status status = answer == NULL ? SPISOR_OUT_OF_MEMORY
                                          : enter_step(connector, step, arguments, answer, &refusal);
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
    spisor_status status = run_step(keys->connector, step, arguments, held);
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

static int has_argument(const weivel_standard_value *arguments, const char *name) {
    for (size_t index = 0; index < arguments->count; index++) {
        if (strcmp(arguments->entries[index].key, name) == 0) {
            return 1;
        }
    }
    return 0;
}

static account_request request_of(const weivel_standard_value *arguments) {
    account_request request;
    request.provider = text_argument(arguments, "provider");
    request.account = text_argument(arguments, "account");
    request.name = text_argument(arguments, "name");
    request.key = text_argument(arguments, "key");
    request.is_agreed = text_argument(arguments, "agree") != NULL;
    request.base_url = text_argument(arguments, "baseUrl");
    return request;
}

static spisor_status refuse_without_key(const char *action, spisor_refusal *refusal) {
    char *detail = text_joined(action, " needs a provider and a key", NULL);
    spisor_status status =
        detail == NULL ? SPISOR_OUT_OF_MEMORY
                       : spisor_refuse(refusal, detail,
                                       "pass --input provider=<id>, and type the key when asked or write it to the command's "
                                       "standard input");
    spisor_memory_release(detail);
    return status;
}

static spisor_status set_key(const custom_connector *connector, const weivel_standard_value *arguments, cJSON *answer,
                             spisor_refusal *refusal) {
    const account_request request = request_of(arguments);
    if (request.provider == NULL || (request.key == NULL && request.base_url == NULL)) {
        return refuse_without_key("set-key", refusal);
    }
    return request.base_url != NULL && !has_argument(arguments, "models")
               ? model_question_ask(connector, &request, answer, refusal)
               : account_set_key(connector, &request, answer, refusal);
}

static spisor_status add_account(const custom_connector *connector, const weivel_standard_value *arguments, cJSON *answer,
                                 spisor_refusal *refusal) {
    const account_request request = request_of(arguments);
    return request.provider == NULL || request.key == NULL ? refuse_without_key("add-account", refusal)
                                                           : account_add(connector, &request, answer, refusal);
}

static spisor_status needs_an_provider(const char *action, spisor_refusal *refusal) {
    char *detail = text_joined(action, " needs a provider's id", NULL);
    spisor_status status =
        detail == NULL ? SPISOR_OUT_OF_MEMORY : spisor_refuse(refusal, detail, "pass --input provider=<id>");
    spisor_memory_release(detail);
    return status;
}

static spisor_status remove_keys(const custom_connector *connector, const weivel_standard_value *arguments, cJSON *answer,
                                 spisor_refusal *refusal) {
    const char *id = text_argument(arguments, "provider");
    return id == NULL || !text_is_name(id) ? needs_an_provider("remove-key", refusal)
                                           : account_remove_all(connector, id, answer, refusal);
}

static spisor_status remove_account(const custom_connector *connector, const weivel_standard_value *arguments, cJSON *answer,
                                    spisor_refusal *refusal) {
    const account_request request = request_of(arguments);
    return request.provider == NULL || !text_is_name(request.provider)
               ? needs_an_provider("remove-account", refusal)
               : account_remove(connector, &request, answer, refusal);
}

static spisor_status put_account_first(const custom_connector *connector, const weivel_standard_value *arguments,
                                       cJSON *answer, spisor_refusal *refusal) {
    const account_request request = request_of(arguments);
    return request.provider == NULL || !text_is_name(request.provider)
               ? needs_an_provider("first-account", refusal)
               : account_put_first(connector, &request, answer, refusal);
}

static spisor_status say_provider(cJSON *answer, const char *id) {
    return cJSON_AddStringToObject(answer, "provider", id) != NULL ? SPISOR_OK : SPISOR_OUT_OF_MEMORY;
}

static spisor_status refuse_unknown(const char *id, spisor_refusal *refusal) {
    char *detail = text_joined("the providers setting holds no provider called ", id, NULL);
    spisor_status status =
        detail == NULL ? SPISOR_OUT_OF_MEMORY : spisor_refuse(refusal, detail, "name one the providers action lists");
    spisor_memory_release(detail);
    return status;
}

/** Pauses or resumes a provider the settings hold, a skipped one too. */
static spisor_status change_paused(const custom_connector *connector, const weivel_standard_value *arguments, int paused,
                                   cJSON *answer, spisor_refusal *refusal) {
    const connector_hooks *hooks = &connector->hooks;
    const char *id = text_argument(arguments, "provider");
    connector_settings settings;
    if (id == NULL || !text_is_name(id)) {
        return needs_an_provider(paused ? "pause" : "resume", refusal);
    }
    spisor_status status = connector_settings_read(&hooks->settings, hooks->http, &settings, refusal);
    if (status == SPISOR_OK) {
        status = provider_named(&settings.providers, id) == NULL
                     ? refuse_unknown(id, refusal)
                     : provider_pause_set(&hooks->accounts, id, paused, refusal);
    }
    connector_settings_release(&settings);
    return status == SPISOR_OK ? say_provider(answer, id) : status;
}

static spisor_status pause_provider(const custom_connector *connector, const weivel_standard_value *arguments,
                                    cJSON *answer, spisor_refusal *refusal) {
    return change_paused(connector, arguments, 1, answer, refusal);
}

static spisor_status resume_provider(const custom_connector *connector, const weivel_standard_value *arguments,
                                     cJSON *answer, spisor_refusal *refusal) {
    return change_paused(connector, arguments, 0, answer, refusal);
}

/** Forgets how a provider that left the settings stood, so one added under its name later starts anew. */
static spisor_status forget_provider(const custom_connector *connector, const weivel_standard_value *arguments,
                                     cJSON *answer, spisor_refusal *refusal) {
    const char *id = text_argument(arguments, "provider");
    if (id == NULL || !text_is_name(id)) {
        return needs_an_provider("remove", refusal);
    }
    spisor_status status = provider_pause_set(&connector->hooks.accounts, id, 0, refusal);
    if (status == SPISOR_OK) {
        status = account_try_again(connector, id, refusal);
    }
    return status == SPISOR_OK ? say_provider(answer, id) : status;
}

/** Has the next request ask every account again, as when the user topped one up, which nothing else tells. */
static spisor_status try_again(const custom_connector *connector, const weivel_standard_value *arguments, cJSON *answer,
                               spisor_refusal *refusal) {
    const char *id = text_argument(arguments, "provider");
    if (id == NULL || !text_is_name(id)) {
        return needs_an_provider("try-again", refusal);
    }
    spisor_status status = account_try_again(connector, id, refusal);
    return status == SPISOR_OK ? say_provider(answer, id) : status;
}

static spisor_status list_providers(const custom_connector *connector, const weivel_standard_value *arguments,
                                    cJSON *answer, spisor_refusal *refusal) {
    (void)arguments;
    return provider_items_list(&connector->hooks, answer, refusal);
}

static weivel_c_status set(void *data, const weivel_standard_value *arguments, weivel_c_operation_answer *answer) {
    return answered_by(data, set_key, arguments, answer);
}

static weivel_c_status drop(void *data, const weivel_standard_value *arguments, weivel_c_operation_answer *answer) {
    return answered_by(data, remove_keys, arguments, answer);
}

static weivel_c_status list(void *data, const weivel_standard_value *arguments, weivel_c_operation_answer *answer) {
    return answered_by(data, list_providers, arguments, answer);
}

static weivel_c_status pause_one(void *data, const weivel_standard_value *arguments, weivel_c_operation_answer *answer) {
    return answered_by(data, pause_provider, arguments, answer);
}

static weivel_c_status resume(void *data, const weivel_standard_value *arguments, weivel_c_operation_answer *answer) {
    return answered_by(data, resume_provider, arguments, answer);
}

static weivel_c_status forget(void *data, const weivel_standard_value *arguments, weivel_c_operation_answer *answer) {
    return answered_by(data, forget_provider, arguments, answer);
}

static weivel_c_status add(void *data, const weivel_standard_value *arguments, weivel_c_operation_answer *answer) {
    return answered_by(data, add_account, arguments, answer);
}

static weivel_c_status drop_one(void *data, const weivel_standard_value *arguments, weivel_c_operation_answer *answer) {
    return answered_by(data, remove_account, arguments, answer);
}

static weivel_c_status put_first(void *data, const weivel_standard_value *arguments, weivel_c_operation_answer *answer) {
    return answered_by(data, put_account_first, arguments, answer);
}

static weivel_c_status ask_again(void *data, const weivel_standard_value *arguments, weivel_c_operation_answer *answer) {
    return answered_by(data, try_again, arguments, answer);
}

void plugin_keys_describe(plugin_keys *keys, const custom_connector *connector) {
    static const char *const NAMES[PLUGIN_KEYS_COUNT] = {"set",    "remove", "list",       "pause",         "resume",
                                                         "forget", "add",    "removeOne", "putFirst", "tryAgain"};
    static const weivel_c_operation_function CALLS[PLUGIN_KEYS_COUNT] = {set,    drop, list,     pause_one, resume,
                                                                          forget, add,  drop_one, put_first, ask_again};
    keys->connector = connector;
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
