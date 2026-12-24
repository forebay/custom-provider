#include "provider.h"

#include <stdio.h>

#include "catalog.h"
#include "endpoint_rules.h"
#include "listed_accounts.h"
#include "reply_stream.h"
#include "serve.h"
#include "spisor/allocation.h"
#include "spisor/definition.h"
#include "text.h"

#define PLACE_BYTES 56
#define HANDLE_ARGUMENT_SHAPE SPISOR_SHAPE_THROUGH(forebay_connector_handle_argument, account)
#define REQUEST_SHAPE SPISOR_SHAPE_THROUGH(forebay_ir_request, extensions)
#define HANDLE_ANSWER_SHAPE SPISOR_SHAPE_THROUGH(forebay_connector_handle_answer, account)
#define NEXT_ANSWER_SHAPE SPISOR_SHAPE_THROUGH(forebay_connector_next_answer, failure)
#define MODELS_ANSWER_SHAPE SPISOR_SHAPE_THROUGH(forebay_connector_models_answer, storage)
#define ACCOUNTS_ARGUMENT_SHAPE SPISOR_SHAPE_THROUGH(forebay_connector_accounts_argument, model)
#define ACCOUNTS_ANSWER_SHAPE SPISOR_SHAPE_THROUGH(forebay_connector_accounts_answer, storage)
#define CANCEL_ARGUMENT_SHAPE SPISOR_SHAPE_THROUGH(forebay_connector_cancel_argument, token)

/** Notes what `says` of the endpoint at `index`, `about` before its name; nothing when `says` is NULL. */
static void note_endpoint(said_once *lines, const endpoint_list *endpoints, size_t index, const char *about,
                          const char *says) {
    if (says == NULL) {
        return;
    }
    char place[PLACE_BYTES];
    snprintf(place, sizeof place, "number %llu of the endpoints setting", (unsigned long long)index + 1);
    const char *id = endpoints->items[index].id;
    char *after = text_joined(": ", says, NULL);
    char *line = after == NULL ? NULL : text_line_about(about, endpoint_has_valid_id(id) ? id : place, after);
    if (line != NULL) {
        said_once_is_first(lines, line);
    }
    spisor_memory_release(line);
    spisor_memory_release(after);
}

static void warn(const void *data, const char *line) {
    const provider_hooks *hooks = data;
    hooks->log(hooks->log_data, PROVIDER_LOG_WARNING, line);
}

/** Logs what is wrong with the settings, each of it once until they change. */
static void warn_of_settings(const custom_provider *provider, const provider_settings *settings) {
    said_once *lines = said_once_create();
    if (lines == NULL) {
        return;
    }
    for (size_t index = 0; index < settings->problem_count; index++) {
        said_once_is_first(lines, settings->problems[index]);
    }
    const endpoint_list *endpoints = &settings->endpoints;
    for (size_t index = 0; index < endpoints->count; index++) {
        const endpoint *item = &endpoints->items[index];
        note_endpoint(lines, endpoints, index, "custom-provider skips the provider ", item->problem);
        note_endpoint(lines, endpoints, index, "custom-provider warns of the provider ", endpoint_warning(item));
    }
    said_once_follow(provider->warned, lines, warn, &provider->hooks);
}

int custom_provider_enter(const custom_provider *provider) {
    return token_table_enter(provider->calls);
}

void custom_provider_leave(const custom_provider *provider) {
    token_table_leave(provider->calls);
}

static int is_ended(const void *data) {
    const custom_provider *provider = data;
    return token_table_ended(provider->calls);
}

lock_waiter custom_provider_waiter(const custom_provider *provider) {
    const lock_waiter waiter = {is_ended, provider};
    return waiter;
}

void custom_provider_end(custom_provider *provider) {
    token_table_end(provider->calls);
    provider->hooks.log_data = NULL;
}

static spisor_status read_models(const custom_provider *provider, forebay_connector_models_answer *answer,
                                 spisor_refusal *refusal) {
    provider_settings settings;
    spisor_status status = provider_settings_read(&provider->hooks.settings, provider->hooks.http, &settings, refusal);
    if (status == SPISOR_OK) {
        warn_of_settings(provider, &settings);
        status = catalog_fill(&settings.endpoints, answer);
    }
    provider_settings_release(&settings);
    return status;
}

static spisor_status models(void *context, forebay_connector_models_answer *answer, spisor_refusal *refusal) {
    const custom_provider *provider = context;
    if (!SPISOR_IS_EMPTY_ANSWER(answer, MODELS_ANSWER_SHAPE)) {
        return spisor_refuse_shape(refusal, "custom-provider's models");
    }
    if (!custom_provider_enter(provider)) {
        return spisor_refuse(refusal, PROVIDER_STOPPED_MESSAGE, NULL);
    }
    spisor_status status = read_models(provider, answer, refusal);
    custom_provider_leave(provider);
    return status;
}

static int is_handle_argument(const forebay_connector_handle_argument *argument) {
    return argument != NULL && spisor_has_shape(argument->size, HANDLE_ARGUMENT_SHAPE) &&
           (argument->headers != NULL || argument->header_count == 0) && argument->request != NULL &&
           spisor_has_shape(argument->request->size, REQUEST_SHAPE) && argument->request->model != NULL;
}

static int is_empty_handle_answer(const forebay_connector_handle_answer *answer) {
    return answer != NULL && spisor_has_shape(answer->size, HANDLE_ANSWER_SHAPE) && answer->response == NULL &&
           answer->failure == NULL && answer->stream == NULL;
}

static spisor_status handle(void *context, const forebay_connector_handle_argument *argument,
                            forebay_connector_handle_answer *answer, spisor_refusal *refusal) {
    if (!is_handle_argument(argument) || !is_empty_handle_answer(answer)) {
        return spisor_refuse_shape(refusal, "custom-provider's handle");
    }
    const custom_provider *provider = context;
    if (!custom_provider_enter(provider)) {
        return serve_stopped(answer);
    }
    spisor_status status = serve_request(provider, argument, answer);
    custom_provider_leave(provider);
    return status;
}

/** Goes on after the provider was ended, since the stream holds all it reads and was cancelled by then. */
static spisor_status next(void *context, forebay_connector_stream *stream, forebay_connector_next_answer *answer) {
    const custom_provider *provider = context;
    if (stream == NULL || answer == NULL || !spisor_has_shape(answer->size, NEXT_ANSWER_SHAPE)) {
        return SPISOR_MALFORMED;
    }
    int entered = custom_provider_enter(provider);
    spisor_status status = reply_stream_next(stream, answer);
    if (entered) {
        custom_provider_leave(provider);
    }
    return status;
}

static void release_stream(void *context, forebay_connector_stream *stream) {
    (void)context;
    reply_stream_release(stream);
}

static void release_models_answer(void *context, forebay_connector_models_answer *answer) {
    (void)context;
    if (answer != NULL && spisor_has_shape(answer->size, MODELS_ANSWER_SHAPE)) {
        catalog_release(answer);
    }
}

static void release_handle_answer(void *context, forebay_connector_handle_answer *answer) {
    (void)context;
    if (answer != NULL && spisor_has_shape(answer->size, HANDLE_ANSWER_SHAPE)) {
        serve_release(answer);
    }
}

static spisor_status cancel(void *context, const forebay_connector_cancel_argument *argument,
                            spisor_refusal *refusal) {
    const custom_provider *provider = context;
    if (argument == NULL || !spisor_has_shape(argument->size, CANCEL_ARGUMENT_SHAPE)) {
        return spisor_refuse_shape(refusal, "custom-provider's cancel");
    }
    token_table_cancel(provider->calls, argument->token);
    return SPISOR_OK;
}

static spisor_status accounts(void *context, const forebay_connector_accounts_argument *argument,
                              forebay_connector_accounts_answer *answer, spisor_refusal *refusal) {
    const custom_provider *provider = context;
    if (argument == NULL || !spisor_has_shape(argument->size, ACCOUNTS_ARGUMENT_SHAPE) || argument->model == NULL ||
        !SPISOR_IS_EMPTY_ANSWER(answer, ACCOUNTS_ANSWER_SHAPE)) {
        return spisor_refuse_shape(refusal, "custom-provider's accounts");
    }
    if (!custom_provider_enter(provider)) {
        return spisor_refuse(refusal, PROVIDER_STOPPED_MESSAGE, NULL);
    }
    spisor_status status = listed_accounts_fill(&provider->hooks, argument->model, answer, refusal);
    custom_provider_leave(provider);
    return status;
}

static void release_accounts_answer(void *context, forebay_connector_accounts_answer *answer) {
    (void)context;
    if (answer != NULL && spisor_has_shape(answer->size, ACCOUNTS_ANSWER_SHAPE)) {
        listed_accounts_release(answer);
    }
}

static void describe(custom_provider *provider) {
    forebay_connector_definition *definition = &provider->definition;
    definition->size = (uint32_t)sizeof *definition;
    definition->context = provider;
    definition->models = models;
    definition->handle = handle;
    definition->next = next;
    definition->release_stream = release_stream;
    definition->release_models_answer = release_models_answer;
    definition->release_handle_answer = release_handle_answer;
    definition->release_refusal = spisor_release_refusal;
    definition->cancel = cancel;
    definition->accounts = accounts;
    definition->release_accounts_answer = release_accounts_answer;
}

custom_provider *custom_provider_open(const provider_hooks *hooks) {
    custom_provider *provider = spisor_memory_allocate_zeroed(1, sizeof *provider);
    if (provider == NULL) {
        return NULL;
    }
    provider->hooks = *hooks;
    provider->calls = token_table_create(hooks->http);
    provider->lowered = said_once_create();
    provider->notes = said_once_create();
    provider->warned = said_once_create();
    provider->refused = refused_thinking_create();
    int is_listed =
        hooks->services == NULL || service_list_open(hooks->services, &provider->services) != SPISOR_OUT_OF_MEMORY;
    provider->hooks.settings.services = provider->services;
    if (provider->calls == NULL || provider->lowered == NULL || provider->notes == NULL || provider->warned == NULL ||
        provider->refused == NULL || !is_listed) {
        custom_provider_close(provider);
        return NULL;
    }
    describe(provider);
    return provider;
}

void custom_provider_close(custom_provider *provider) {
    if (provider != NULL) {
        said_once_free(provider->lowered);
        said_once_free(provider->notes);
        said_once_free(provider->warned);
        refused_thinking_free(provider->refused);
        token_table_free(provider->calls);
        service_list_free(provider->services);
        spisor_memory_release(provider);
    }
}
