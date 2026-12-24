/**
 * @file
 * A test-only C plugin consuming `forebay.connector`, as a proxy does, so the proof calls the connector across the real
 * host. Each service its manifest provides is registered as methods whose answers are one line of text: `models` the
 * first implementation's catalog, `handle` one request for the text argument `model` (`stream` "yes" to ask for a
 * stream) summarised, and `cancel` the same with its token cancelled from another thread while the answer, or the stream
 * it was answered with, is waited for. `handle` takes an `account` to serve on, and `accounts` lists those of a `model`.
 *
 * One activated while `<activations>.read` holds a model takes that file away and reads a stream of that model on a thread
 * of its own until its process is killed, noting `caller reads` in the activations once the first text arrived.
 */

#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <weivel/c/context.h>
#include <weivel/c/context/operations.h>
#include <weivel/c/host/entry.h>

#include "connector_call.h"
#include "forebay/connector.h"
#include "threads.h"

#if defined(_WIN32)
#define CALLER_EXPORT __declspec(dllexport)
#define pause_milliseconds(milliseconds) Sleep(milliseconds)
#else
#include <time.h>
#define CALLER_EXPORT __attribute__((visibility("default")))
static void pause_milliseconds(long milliseconds) {
    struct timespec pause = {milliseconds / 1000, (milliseconds % 1000) * 1000000L};
    nanosleep(&pause, NULL);
}
#endif

#define CAPABILITY "forebay.connector"
#define OPERATION_COUNT 4
#define MOST_ACTIVATIONS 8
#define LINE_BYTES 8192
#define SAID_BYTES 4096
#define CANCELLED_TOKEN 7
#define CANCEL_AFTER_MILLISECONDS 200

typedef struct activation {
    weivel_c_context *context;
    weivel_c_operation operations[OPERATION_COUNT];
    const weivel_c_operation *listed[OPERATION_COUNT];
    weivel_c_methods methods;
} activation;

static activation *activations[MOST_ACTIVATIONS];

static void release_text(void *data, weivel_c_operation_answer *answer) {
    free(data);
    answer->result.text = NULL;
}

static weivel_c_status answer_text(weivel_c_operation_answer *answer, char *text) {
    answer->result.kind = WEIVEL_STANDARD_VALUE_TEXT;
    answer->result.text = text;
    answer->result.length = strlen(text);
    answer->release = release_text;
    answer->release_data = text;
    return WEIVEL_C_STATUS_OK;
}

static weivel_c_status fail(weivel_c_operation_answer *answer, const char *reason) {
    answer->reason = reason;
    return WEIVEL_C_STATUS_FAILED;
}

/** The text argument `key`, "" when the call has none. */
static const char *text_argument(const weivel_standard_value *arguments, const char *key) {
    for (size_t index = 0; arguments->kind == WEIVEL_STANDARD_VALUE_RECORD && index < arguments->count; index++) {
        const weivel_standard_entry *entry = &arguments->entries[index];
        if (strcmp(entry->key, key) == 0 && entry->value.kind == WEIVEL_STANDARD_VALUE_TEXT) {
            return entry->value.text;
        }
    }
    return "";
}

/** The first verified connector, into `*connector` with `list` holding it until released; 0 when there is none. */
static int first_connector(const activation *self, weivel_c_implementations *list,
                          const forebay_connector_definition **connector) {
    weivel_c_implementations empty = WEIVEL_INIT(weivel_c_implementations);
    *list = empty;
    if (weivel_c_context_all_capabilities(self->context, CAPABILITY, list, NULL) != WEIVEL_C_STATUS_OK ||
        list->count == 0) {
        return 0;
    }
    *connector = list->items[0];
    return 1;
}

static weivel_c_status models(void *data, const weivel_standard_value *arguments, weivel_c_operation_answer *answer) {
    (void)arguments;
    weivel_c_implementations list;
    const forebay_connector_definition *connector = NULL;
    if (!first_connector(data, &list, &connector)) {
        weivel_c_implementations_release(&list);
        return fail(answer, "no provider is verified");
    }
    forebay_connector_models_answer catalog = SPISOR_INIT(forebay_connector_models_answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    char *text = malloc(LINE_BYTES);
    if (connector->models(connector->context, &catalog, &refusal) == SPISOR_OK) {
        snprintf(text, LINE_BYTES, "%s:", catalog.provider);
        for (size_t index = 0; index < catalog.model_count; index++) {
            const forebay_catalog_model *model = &catalog.models[index];
            snprintf(text + strlen(text), LINE_BYTES - strlen(text), " %s", model->id);
            if (model->has_context) {
                snprintf(text + strlen(text), LINE_BYTES - strlen(text), "[%.0f]", (double)model->context);
            }
        }
        connector->release_models_answer(connector->context, &catalog);
    } else {
        snprintf(text, LINE_BYTES, "refused: %s", refusal.detail == NULL ? "-" : refusal.detail);
    }
    connector->release_refusal(connector->context, &refusal);
    weivel_c_implementations_release(&list);
    return answer_text(answer, text);
}

/** The accounts of the text argument `model`, each `<id> free`, `<id> limited` or `<id> refused`. */
static void summarise_accounts(const forebay_connector_definition *connector, const char *model, char *text) {
    forebay_connector_accounts_argument argument = SPISOR_INIT(forebay_connector_accounts_argument);
    forebay_connector_accounts_answer listed = SPISOR_INIT(forebay_connector_accounts_answer);
    argument.model = model;
    spisor_status status = connector->accounts(connector->context, &argument, &listed, NULL);
    snprintf(text, LINE_BYTES, "accounts, status %d:", (int)status);
    for (size_t index = 0; index < listed.count; index++) {
        const forebay_provider_account *account = &listed.accounts[index];
        snprintf(text + strlen(text), LINE_BYTES - strlen(text), " %s %s", account->id,
                 account->available ? "free" : account->knows_available_at ? "limited" : "refused");
    }
    connector->release_accounts_answer(connector->context, &listed);
}

static weivel_c_status accounts(void *data, const weivel_standard_value *arguments, weivel_c_operation_answer *answer) {
    weivel_c_implementations list;
    const forebay_connector_definition *connector = NULL;
    if (!first_connector(data, &list, &connector)) {
        weivel_c_implementations_release(&list);
        return fail(answer, "no provider is verified");
    }
    char *text = malloc(LINE_BYTES);
    summarise_accounts(connector, text_argument(arguments, "model"), text);
    weivel_c_implementations_release(&list);
    return answer_text(answer, text);
}

static void summarise_stream(const forebay_connector_definition *connector, forebay_connector_stream *stream,
                             char *text) {
    char said[SAID_BYTES] = "";
    char ended[SAID_BYTES] = "ended";
    forebay_connector_next_answer next = SPISOR_INIT(forebay_connector_next_answer);
    while (connector_next(connector, stream, &next) == SPISOR_OK && next.kind == FOREBAY_CONNECTOR_NEXT_EVENT) {
        if (next.event->text != NULL) {
            snprintf(said + strlen(said), sizeof said - strlen(said), "%s", next.event->text);
        }
    }
    if (next.kind == FOREBAY_CONNECTOR_NEXT_FAILURE) {
        snprintf(ended, sizeof ended, "failed: %s", next.failure);
    }
    connector->release_stream(connector->context, stream);
    snprintf(text, LINE_BYTES, "stream: %.2000s, %.2000s", said, ended);
}

static void summarise(const forebay_connector_definition *connector, spisor_status status,
                      forebay_connector_handle_answer *served, char *text) {
    if (status != SPISOR_OK) {
        snprintf(text, LINE_BYTES, "status %d", (int)status);
    } else if (served->kind == FOREBAY_CONNECTOR_HANDLE_RESPONSE) {
        snprintf(text, LINE_BYTES, "response: %s", served->response->content[0].text);
    } else if (served->kind == FOREBAY_CONNECTOR_HANDLE_FAILURE) {
        const forebay_ir_failure *failure = served->failure;
        snprintf(text, LINE_BYTES, "failure %u retry %s %.0f: %s", failure->status,
                 failure->has_retry_after ? "after" : "unknown", failure->retry_after_milliseconds, failure->body);
    } else if (served->kind == FOREBAY_CONNECTOR_HANDLE_STREAM) {
        summarise_stream(connector, served->stream, text);
    } else {
        snprintf(text, LINE_BYTES, "thrown: %s", served->message == NULL ? "-" : served->message);
    }
}

/** One user message asking for `model`; its parts live in the struct. */
typedef struct asked_request {
    forebay_ir_request request;
    forebay_ir_message message;
    forebay_ir_block block;
} asked_request;

static void ask_for(asked_request *asked, const char *model, uint32_t stream) {
    memset(asked, 0, sizeof *asked);
    asked->block.kind = FOREBAY_IR_BLOCK_TEXT;
    asked->block.text = "Hello?";
    asked->message.role = "user";
    asked->message.content = &asked->block;
    asked->message.content_count = 1;
    asked->request.size = (uint32_t)sizeof asked->request;
    asked->request.model = model;
    asked->request.messages = &asked->message;
    asked->request.message_count = 1;
    asked->request.stream = stream;
    asked->request.has_max_tokens = 1;
    asked->request.max_tokens = 64;
}

/** Cancels CANCELLED_TOKEN a while after it starts, so what it ends is being waited for by then. */
static void cancel_on_thread(void *data) {
    const forebay_connector_definition *connector = data;
    forebay_connector_cancel_argument cancel = SPISOR_INIT(forebay_connector_cancel_argument);
    cancel.token = CANCELLED_TOKEN;
    pause_milliseconds(CANCEL_AFTER_MILLISECONDS);
    connector->cancel(connector->context, &cancel, NULL);
}

/** One request for the arguments' model, summarised into `text`; a cancelled stream is cancelled once it was answered. */
static void request_once(const forebay_connector_definition *connector, const weivel_standard_value *arguments,
                         int cancelled, char *text) {
    asked_request asked;
    test_thread thread;
    int streams = strcmp(text_argument(arguments, "stream"), "yes") == 0;
    ask_for(&asked, text_argument(arguments, "model"), (uint32_t)streams);
    forebay_connector_handle_argument argument = SPISOR_INIT(forebay_connector_handle_argument);
    argument.request = &asked.request;
    argument.token = CANCELLED_TOKEN;
    argument.account = text_argument(arguments, "account")[0] == '\0' ? NULL : text_argument(arguments, "account");
    forebay_connector_handle_answer served = SPISOR_INIT(forebay_connector_handle_answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    int cancelling = cancelled && !streams && start_test_thread(&thread, cancel_on_thread, (void *)connector);
    spisor_status status = connector->handle(connector->context, &argument, &served, &refusal);
    cancelling = cancelling || (cancelled && start_test_thread(&thread, cancel_on_thread, (void *)connector));
    summarise(connector, status, &served, text);
    if (cancelling) {
        join_test_thread(&thread);
    }
    connector->release_handle_answer(connector->context, &served);
    connector->release_refusal(connector->context, &refusal);
}

static weivel_c_status answer_request(void *data, const weivel_standard_value *arguments, int cancelled,
                                      weivel_c_operation_answer *answer) {
    weivel_c_implementations list;
    const forebay_connector_definition *connector = NULL;
    if (!first_connector(data, &list, &connector)) {
        weivel_c_implementations_release(&list);
        return fail(answer, "no provider is verified");
    }
    char *text = malloc(LINE_BYTES);
    request_once(connector, arguments, cancelled, text);
    weivel_c_implementations_release(&list);
    return answer_text(answer, text);
}

static weivel_c_status handle(void *data, const weivel_standard_value *arguments, weivel_c_operation_answer *answer) {
    return answer_request(data, arguments, 0, answer);
}

static weivel_c_status cancel(void *data, const weivel_standard_value *arguments, weivel_c_operation_answer *answer) {
    return answer_request(data, arguments, 1, answer);
}

/** The model the file beside the activations asks to read, taken from it; 0 for none. */
static int take_model_to_read(char *model, size_t capacity) {
    const char *activations_path = getenv("SPISOR_FIXTURE_ACTIVATIONS");
    char path[1024];
    snprintf(path, sizeof path, "%s.read", activations_path == NULL ? "" : activations_path);
    FILE *file = fopen(path, "r");
    if (file == NULL) {
        return 0;
    }
    model[fread(model, 1, capacity - 1, file)] = '\0';
    fclose(file);
    return remove(path) == 0;
}

static void note(const char *line) {
    FILE *file = fopen(getenv("SPISOR_FIXTURE_ACTIVATIONS"), "a");
    if (file != NULL) {
        fprintf(file, "%s\n", line);
        fclose(file);
    }
}

static void read_and_note(const forebay_connector_definition *connector, forebay_connector_stream *stream) {
    forebay_connector_next_argument argument = SPISOR_INIT(forebay_connector_next_argument);
    forebay_connector_next_answer next = SPISOR_INIT(forebay_connector_next_answer);
    argument.token = CANCELLED_TOKEN;
    while (connector->next(connector->context, stream, &argument, &next) == SPISOR_OK && next.kind == FOREBAY_CONNECTOR_NEXT_EVENT) {
        if (next.event->text != NULL) {
            note("caller reads");
        }
    }
    note("caller was answered to the end");
}

/** Waits for the connector of the other layer, which joins after this plugin was activated. */
static void read_on_thread(void *data) {
    static char model[SAID_BYTES];
    const activation *self = data;
    const forebay_connector_definition *connector = NULL;
    weivel_c_implementations list;
    if (!take_model_to_read(model, sizeof model)) {
        return;
    }
    while (!first_connector(self, &list, &connector)) {
        weivel_c_implementations_release(&list);
        pause_milliseconds(CANCEL_AFTER_MILLISECONDS);
    }
    asked_request asked;
    forebay_connector_handle_argument argument = SPISOR_INIT(forebay_connector_handle_argument);
    forebay_connector_handle_answer answer = SPISOR_INIT(forebay_connector_handle_answer);
    ask_for(&asked, model, 1);
    argument.request = &asked.request;
    argument.token = CANCELLED_TOKEN;
    if (connector->handle(connector->context, &argument, &answer, NULL) == SPISOR_OK && answer.stream != NULL) {
        read_and_note(connector, answer.stream);
    } else {
        note("caller got no stream");
    }
}

static void describe_methods(activation *self) {
    static const char *const NAMES[OPERATION_COUNT] = {"models", "handle", "cancel", "accounts"};
    static const weivel_c_operation_function CALLS[OPERATION_COUNT] = {models, handle, cancel, accounts};
    for (size_t index = 0; index < OPERATION_COUNT; index++) {
        self->operations[index].size = (uint32_t)sizeof self->operations[index];
        self->operations[index].name = NAMES[index];
        self->operations[index].call = CALLS[index];
        self->operations[index].data = self;
        self->listed[index] = &self->operations[index];
    }
    self->methods.size = (uint32_t)sizeof self->methods;
    self->methods.operations = self->listed;
    self->methods.count = OPERATION_COUNT;
}

static int keep(activation *self) {
    for (size_t index = 0; index < MOST_ACTIVATIONS; index++) {
        if (activations[index] == NULL) {
            activations[index] = self;
            return 1;
        }
    }
    return 0;
}

static uint32_t activate(void *data, weivel_c_context *context, weivel_c_completion *completion, const char **reason) {
    (void)data;
    (void)completion;
    const weivel_manifest *manifest = NULL;
    activation *self = calloc(1, sizeof *self);
    if (self == NULL || !keep(self) || weivel_c_context_manifest(context, &manifest) != WEIVEL_C_STATUS_OK) {
        free(self);
        *reason = "the caller could not be activated";
        return WEIVEL_C_ENTRY_FAILED;
    }
    self->context = context;
    describe_methods(self);
    for (uint32_t index = 0; index < manifest->services.provides.count; index++) {
        if (weivel_c_context_register_methods(context, manifest->services.provides.items[index].id, &self->methods,
                                              NULL, NULL, NULL) != WEIVEL_C_STATUS_OK) {
            *reason = "a service the manifest provides could not be registered";
            return WEIVEL_C_ENTRY_FAILED;
        }
    }
    static test_thread reading;
    start_test_thread(&reading, read_on_thread, self);
    return WEIVEL_C_ENTRY_DONE;
}

static uint32_t deactivate(void *data, weivel_c_context *context, weivel_c_completion *completion,
                           const char **reason) {
    (void)data;
    (void)completion;
    (void)reason;
    for (size_t index = 0; index < MOST_ACTIVATIONS; index++) {
        if (activations[index] != NULL && activations[index]->context == context) {
            free(activations[index]);
            activations[index] = NULL;
        }
    }
    return WEIVEL_C_ENTRY_DONE;
}

CALLER_EXPORT weivel_c_status weivel_c_plugin_entry(weivel_c_entry *entry) {
    entry->activate = activate;
    entry->deactivate = deactivate;
    entry->data = NULL;
    return WEIVEL_C_STATUS_OK;
}
