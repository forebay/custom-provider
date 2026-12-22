/**
 * @file
 * A test-only C plugin consuming `forebay.provider`, as a proxy does, so the proof calls the provider across the real
 * host. Each service its manifest provides is registered as methods whose answers are one line of text: `models` the
 * first implementation's catalog, `handle` one request for the text argument `model` (`stream` "yes" to ask for a
 * stream) summarised, `cancel` one cancelled from another thread while it waits, and `leave-stream` a stream for `model`
 * whose token is cancelled once it was handed back, read to its first text and then released.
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

#include "forebay/provider.h"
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

#define CAPABILITY "forebay.provider"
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

/** The first verified provider, into `*provider` with `list` holding it until released; 0 when there is none. */
static int first_provider(const activation *self, weivel_c_implementations *list,
                          const forebay_provider_definition **provider) {
    weivel_c_implementations empty = WEIVEL_INIT(weivel_c_implementations);
    *list = empty;
    if (weivel_c_context_all_capabilities(self->context, CAPABILITY, list, NULL) != WEIVEL_C_STATUS_OK ||
        list->count == 0) {
        return 0;
    }
    *provider = list->items[0];
    return 1;
}

static weivel_c_status models(void *data, const weivel_standard_value *arguments, weivel_c_operation_answer *answer) {
    (void)arguments;
    weivel_c_implementations list;
    const forebay_provider_definition *provider = NULL;
    if (!first_provider(data, &list, &provider)) {
        weivel_c_implementations_release(&list);
        return fail(answer, "no provider is verified");
    }
    forebay_provider_models_answer catalog = SPISOR_INIT(forebay_provider_models_answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    char *text = malloc(LINE_BYTES);
    if (provider->models(provider->context, &catalog, &refusal) == SPISOR_OK) {
        snprintf(text, LINE_BYTES, "%s:", catalog.provider.provider);
        for (size_t index = 0; index < catalog.provider.model_count; index++) {
            snprintf(text + strlen(text), LINE_BYTES - strlen(text), " %s", catalog.provider.models[index].id);
        }
        provider->release_models_answer(provider->context, &catalog);
    } else {
        snprintf(text, LINE_BYTES, "refused: %s", refusal.detail == NULL ? "-" : refusal.detail);
    }
    provider->release_refusal(provider->context, &refusal);
    weivel_c_implementations_release(&list);
    return answer_text(answer, text);
}

static void summarise_stream(const forebay_provider_definition *provider, forebay_provider_stream *stream,
                             char *text) {
    char said[SAID_BYTES] = "";
    char ended[SAID_BYTES] = "ended";
    forebay_provider_next_answer next = SPISOR_INIT(forebay_provider_next_answer);
    while (provider->next(provider->context, stream, &next) == SPISOR_OK && next.kind == FOREBAY_PROVIDER_NEXT_EVENT) {
        if (next.event->text != NULL) {
            snprintf(said + strlen(said), sizeof said - strlen(said), "%s", next.event->text);
        }
    }
    if (next.kind == FOREBAY_PROVIDER_NEXT_FAILURE) {
        snprintf(ended, sizeof ended, "failed: %s", next.failure);
    }
    provider->release_stream(provider->context, stream);
    snprintf(text, LINE_BYTES, "stream: %.2000s, %.2000s", said, ended);
}

static void summarise(const forebay_provider_definition *provider, spisor_status status,
                      forebay_provider_handle_answer *served, char *text) {
    if (status != SPISOR_OK) {
        snprintf(text, LINE_BYTES, "status %d", (int)status);
    } else if (served->kind == FOREBAY_PROVIDER_HANDLE_RESPONSE) {
        snprintf(text, LINE_BYTES, "response: %s", served->response->content[0].text);
    } else if (served->kind == FOREBAY_PROVIDER_HANDLE_FAILURE) {
        const forebay_ir_failure *failure = served->failure;
        snprintf(text, LINE_BYTES, "failure %u retry %s %.0f: %s", failure->status,
                 failure->has_retry_after ? "after" : "unknown", failure->retry_after_milliseconds, failure->body);
    } else if (served->kind == FOREBAY_PROVIDER_HANDLE_STREAM) {
        summarise_stream(provider, served->stream, text);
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

static void cancel_token(const forebay_provider_definition *provider) {
    forebay_provider_cancel_argument cancel = SPISOR_INIT(forebay_provider_cancel_argument);
    cancel.token = CANCELLED_TOKEN;
    provider->cancel(provider->context, &cancel, NULL);
}

/** Cancels CANCELLED_TOKEN a while after it starts, so the request is waiting for its answer by then. */
static void cancel_on_thread(void *data) {
    pause_milliseconds(CANCEL_AFTER_MILLISECONDS);
    cancel_token(data);
}

/** Reads the stream to its first text and releases it, which ends it upstream though the vendor holds it open. */
static void leave_stream(const forebay_provider_definition *provider, forebay_provider_stream *stream, char *text) {
    forebay_provider_next_answer next = SPISOR_INIT(forebay_provider_next_answer);
    snprintf(text, LINE_BYTES, "stream: nothing");
    while (provider->next(provider->context, stream, &next) == SPISOR_OK && next.kind == FOREBAY_PROVIDER_NEXT_EVENT) {
        if (next.event->text != NULL) {
            snprintf(text, LINE_BYTES, "stream: %.2000s, left", next.event->text);
            break;
        }
    }
    provider->release_stream(provider->context, stream);
}

/** What is done with a request beside asking it. */
typedef enum request_fate { REQUEST_READ, REQUEST_CANCELLED, REQUEST_LEFT } request_fate;

/** One request for the arguments' model, summarised into `text`. */
static void request_once(const forebay_provider_definition *provider, const weivel_standard_value *arguments,
                         request_fate fate, char *text) {
    asked_request asked;
    test_thread thread;
    int streams = fate == REQUEST_LEFT || strcmp(text_argument(arguments, "stream"), "yes") == 0;
    ask_for(&asked, text_argument(arguments, "model"), (uint32_t)streams);
    forebay_provider_handle_argument argument = SPISOR_INIT(forebay_provider_handle_argument);
    argument.request = &asked.request;
    argument.token = CANCELLED_TOKEN;
    forebay_provider_handle_answer served = SPISOR_INIT(forebay_provider_handle_answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    int cancelling = fate == REQUEST_CANCELLED && start_test_thread(&thread, cancel_on_thread, (void *)provider);
    spisor_status status = provider->handle(provider->context, &argument, &served, &refusal);
    if (cancelling) {
        join_test_thread(&thread);
    }
    if (fate == REQUEST_LEFT && status == SPISOR_OK && served.kind == FOREBAY_PROVIDER_HANDLE_STREAM) {
        cancel_token(provider);
        leave_stream(provider, served.stream, text);
    } else {
        summarise(provider, status, &served, text);
    }
    provider->release_handle_answer(provider->context, &served);
    provider->release_refusal(provider->context, &refusal);
}

static weivel_c_status answer_request(void *data, const weivel_standard_value *arguments, request_fate fate,
                                      weivel_c_operation_answer *answer) {
    weivel_c_implementations list;
    const forebay_provider_definition *provider = NULL;
    if (!first_provider(data, &list, &provider)) {
        weivel_c_implementations_release(&list);
        return fail(answer, "no provider is verified");
    }
    char *text = malloc(LINE_BYTES);
    request_once(provider, arguments, fate, text);
    weivel_c_implementations_release(&list);
    return answer_text(answer, text);
}

static weivel_c_status handle(void *data, const weivel_standard_value *arguments, weivel_c_operation_answer *answer) {
    return answer_request(data, arguments, REQUEST_READ, answer);
}

static weivel_c_status cancel(void *data, const weivel_standard_value *arguments, weivel_c_operation_answer *answer) {
    return answer_request(data, arguments, REQUEST_CANCELLED, answer);
}

static weivel_c_status leave(void *data, const weivel_standard_value *arguments, weivel_c_operation_answer *answer) {
    return answer_request(data, arguments, REQUEST_LEFT, answer);
}

static void describe_methods(activation *self) {
    static const char *const NAMES[OPERATION_COUNT] = {"models", "handle", "cancel", "leave-stream"};
    static const weivel_c_operation_function CALLS[OPERATION_COUNT] = {models, handle, cancel, leave};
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
