#include "provider.h"

#include "catalog.h"
#include "endpoint_rules.h"
#include "listed_accounts.h"
#include "reply_stream.h"
#include "serve.h"
#include "spisor/allocation.h"
#include "spisor/definition.h"
#include "text.h"

#define HANDLE_ARGUMENT_SHAPE SPISOR_SHAPE_THROUGH(forebay_provider_handle_argument, header_count)
#define REQUEST_SHAPE SPISOR_SHAPE_THROUGH(forebay_ir_request, extensions)
#define HANDLE_ANSWER_SHAPE SPISOR_SHAPE_THROUGH(forebay_provider_handle_answer, stream)
#define NEXT_ANSWER_SHAPE SPISOR_SHAPE_THROUGH(forebay_provider_next_answer, failure)
#define MODELS_ANSWER_SHAPE SPISOR_SHAPE_THROUGH(forebay_provider_models_answer, storage)
#define ACCOUNTS_ARGUMENT_SHAPE SPISOR_SHAPE_THROUGH(forebay_provider_accounts_argument, model)
#define ACCOUNTS_ANSWER_SHAPE SPISOR_SHAPE_THROUGH(forebay_provider_accounts_answer, storage)
#define CANCEL_ARGUMENT_SHAPE SPISOR_SHAPE_THROUGH(forebay_provider_cancel_argument, token)

static void log_problems(const custom_provider *provider, const provider_settings *settings) {
    for (size_t index = 0; index < settings->problem_count; index++) {
        provider->hooks.log(provider->hooks.log_data, PROVIDER_LOG_WARNING, settings->problems[index]);
    }
}

/** Logs what `says` of the endpoint, `about` before it; nothing when `says` is NULL. */
static void log_endpoint(const custom_provider *provider, const char *about, const endpoint *item, const char *says) {
    if (says == NULL) {
        return;
    }
    char *line = text_joined(about, item->id == NULL ? "without an id" : item->id, ": ", says, NULL);
    if (line != NULL) {
        provider->hooks.log(provider->hooks.log_data, PROVIDER_LOG_WARNING, line);
    }
    spisor_memory_release(line);
}

static void log_endpoints(const custom_provider *provider, const endpoint_list *endpoints) {
    for (size_t index = 0; index < endpoints->count; index++) {
        const endpoint *item = &endpoints->items[index];
        log_endpoint(provider, "custom-provider skips the provider ", item, item->problem);
        log_endpoint(provider, "custom-provider warns of the provider ", item, endpoint_warning(item));
    }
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
}

static spisor_status read_models(const custom_provider *provider, forebay_provider_models_answer *answer,
                                 spisor_refusal *refusal) {
    provider_settings settings;
    spisor_status status = provider_settings_read(&provider->hooks.settings, provider->hooks.http, &settings, refusal);
    if (status == SPISOR_OK) {
        log_problems(provider, &settings);
        log_endpoints(provider, &settings.endpoints);
        status = catalog_fill(&settings.endpoints, answer);
    }
    provider_settings_release(&settings);
    return status;
}

static spisor_status models(void *context, forebay_provider_models_answer *answer, spisor_refusal *refusal) {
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

static int is_handle_argument(const forebay_provider_handle_argument *argument) {
    return argument != NULL && spisor_has_shape(argument->size, HANDLE_ARGUMENT_SHAPE) &&
           (argument->headers != NULL || argument->header_count == 0) && argument->request != NULL &&
           spisor_has_shape(argument->request->size, REQUEST_SHAPE) && argument->request->model != NULL;
}

static int is_empty_handle_answer(const forebay_provider_handle_answer *answer) {
    return answer != NULL && spisor_has_shape(answer->size, HANDLE_ANSWER_SHAPE) && answer->response == NULL &&
           answer->failure == NULL && answer->stream == NULL;
}

static spisor_status handle(void *context, const forebay_provider_handle_argument *argument,
                            forebay_provider_handle_answer *answer, spisor_refusal *refusal) {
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
static spisor_status next(void *context, forebay_provider_stream *stream, forebay_provider_next_answer *answer) {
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

static void release_stream(void *context, forebay_provider_stream *stream) {
    (void)context;
    reply_stream_release(stream);
}

static void release_models_answer(void *context, forebay_provider_models_answer *answer) {
    (void)context;
    if (answer != NULL && spisor_has_shape(answer->size, MODELS_ANSWER_SHAPE)) {
        catalog_release(answer);
    }
}

static void release_handle_answer(void *context, forebay_provider_handle_answer *answer) {
    (void)context;
    if (answer != NULL && spisor_has_shape(answer->size, HANDLE_ANSWER_SHAPE)) {
        serve_release(answer);
    }
}

static spisor_status cancel(void *context, const forebay_provider_cancel_argument *argument,
                            spisor_refusal *refusal) {
    const custom_provider *provider = context;
    if (argument == NULL || !spisor_has_shape(argument->size, CANCEL_ARGUMENT_SHAPE)) {
        return spisor_refuse_shape(refusal, "custom-provider's cancel");
    }
    token_table_cancel(provider->calls, argument->token);
    return SPISOR_OK;
}

static spisor_status accounts(void *context, const forebay_provider_accounts_argument *argument,
                              forebay_provider_accounts_answer *answer, spisor_refusal *refusal) {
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

static void release_accounts_answer(void *context, forebay_provider_accounts_answer *answer) {
    (void)context;
    if (answer != NULL && spisor_has_shape(answer->size, ACCOUNTS_ANSWER_SHAPE)) {
        listed_accounts_release(answer);
    }
}

static void describe(custom_provider *provider) {
    forebay_provider_definition *definition = &provider->definition;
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
    provider->refused = refused_thinking_create();
    int is_listed =
        hooks->services == NULL || service_list_open(hooks->services, &provider->services) != SPISOR_OUT_OF_MEMORY;
    provider->hooks.settings.services = provider->services;
    if (provider->calls == NULL || provider->lowered == NULL || provider->notes == NULL || provider->refused == NULL ||
        !is_listed) {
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
        refused_thinking_free(provider->refused);
        token_table_free(provider->calls);
        service_list_free(provider->services);
        spisor_memory_release(provider);
    }
}
