#include "connector.h"

#include <stdio.h>

#include "catalog.h"
#include "provider_rules.h"
#include "listed_accounts.h"
#include "reply_stream.h"
#include "serve.h"
#include "spisor/allocation.h"
#include "spisor/definition.h"
#include "text.h"

#define PLACE_BYTES 56
#define HANDLE_ARGUMENT_SHAPE SPISOR_SHAPE_THROUGH(forebay_connector_handle_argument, account)
#define REQUEST_SHAPE SPISOR_SHAPE_THROUGH(forebay_ir_request, shows_thinking)
#define HANDLE_ANSWER_SHAPE SPISOR_SHAPE_THROUGH(forebay_connector_handle_answer, account)
#define NEXT_ANSWER_SHAPE SPISOR_SHAPE_THROUGH(forebay_connector_next_answer, failure)
#define MODELS_ANSWER_SHAPE SPISOR_SHAPE_THROUGH(forebay_connector_models_answer, storage)
#define ACCOUNTS_ARGUMENT_SHAPE SPISOR_SHAPE_THROUGH(forebay_connector_accounts_argument, model)
#define ACCOUNTS_ANSWER_SHAPE SPISOR_SHAPE_THROUGH(forebay_connector_accounts_answer, storage)
#define CANCEL_ARGUMENT_SHAPE SPISOR_SHAPE_THROUGH(forebay_connector_cancel_argument, token)
#define NEXT_ARGUMENT_SHAPE SPISOR_SHAPE_THROUGH(forebay_connector_next_argument, token)

/** Notes what `says` of the provider at `index`, `about` before its name; nothing when `says` is NULL. */
static void note_provider(said_once *lines, const provider_list *providers, size_t index, const char *about,
                          const char *says) {
    if (says == NULL) {
        return;
    }
    char place[PLACE_BYTES];
    snprintf(place, sizeof place, "number %llu of the providers setting", (unsigned long long)index + 1);
    const char *id = providers->items[index].id;
    char *after = text_joined(": ", says, NULL);
    char *line = after == NULL ? NULL : text_line_about(about, provider_has_valid_id(id) ? id : place, after);
    if (line != NULL) {
        said_once_is_first(lines, line);
    }
    spisor_memory_release(line);
    spisor_memory_release(after);
}

static void warn(const void *data, const char *line) {
    const connector_hooks *hooks = data;
    hooks->log(hooks->log_data, CONNECTOR_LOG_WARNING, line);
}

/** Logs what is wrong with the settings, each of it once until they change. */
static void warn_of_settings(const custom_connector *connector, const connector_settings *settings) {
    said_once *lines = said_once_create();
    if (lines == NULL) {
        return;
    }
    for (size_t index = 0; index < settings->problem_count; index++) {
        said_once_is_first(lines, settings->problems[index]);
    }
    const provider_list *providers = &settings->providers;
    for (size_t index = 0; index < providers->count; index++) {
        const provider *item = &providers->items[index];
        note_provider(lines, providers, index, "custom-connector skips the provider ", item->problem);
        note_provider(lines, providers, index, "custom-connector warns of the provider ", provider_warning(item));
    }
    said_once_follow(connector->warned, lines, warn, &connector->hooks);
}

int custom_connector_enter(const custom_connector *connector) {
    return token_table_enter(connector->calls);
}

void custom_connector_leave(const custom_connector *connector) {
    token_table_leave(connector->calls);
}

static int is_ended(const void *data) {
    const custom_connector *connector = data;
    return token_table_ended(connector->calls);
}

lock_waiter custom_connector_waiter(const custom_connector *connector) {
    const lock_waiter waiter = {is_ended, connector};
    return waiter;
}

void custom_connector_end(custom_connector *connector) {
    token_table_end(connector->calls);
    connector->hooks.log_data = NULL;
}

static spisor_status read_models(const custom_connector *connector, forebay_connector_models_answer *answer,
                                 spisor_refusal *refusal) {
    connector_settings settings;
    spisor_status status = connector_settings_read(&connector->hooks.settings, connector->hooks.http, &settings, refusal);
    if (status == SPISOR_OK) {
        warn_of_settings(connector, &settings);
        status = catalog_fill(&settings.providers, answer);
    }
    connector_settings_release(&settings);
    return status;
}

static spisor_status models(void *context, forebay_connector_models_answer *answer, spisor_refusal *refusal) {
    const custom_connector *connector = context;
    if (!SPISOR_IS_EMPTY_ANSWER(answer, MODELS_ANSWER_SHAPE)) {
        return spisor_refuse_shape(refusal, "custom-connector's models");
    }
    if (!custom_connector_enter(connector)) {
        return spisor_refuse(refusal, CONNECTOR_STOPPED_MESSAGE, NULL);
    }
    spisor_status status = read_models(connector, answer, refusal);
    custom_connector_leave(connector);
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
        return spisor_refuse_shape(refusal, "custom-connector's handle");
    }
    const custom_connector *connector = context;
    if (!custom_connector_enter(connector)) {
        return serve_stopped(answer);
    }
    spisor_status status = serve_request(connector, argument, answer);
    custom_connector_leave(connector);
    return status;
}

/** Goes on after the connector was ended, since the stream holds all it reads and was cancelled by then. */
static spisor_status next(void *context, forebay_connector_stream *stream, const forebay_connector_next_argument *argument,
                          forebay_connector_next_answer *answer) {
    const custom_connector *connector = context;
    if (stream == NULL || argument == NULL || !spisor_has_shape(argument->size, NEXT_ARGUMENT_SHAPE) || answer == NULL ||
        !spisor_has_shape(answer->size, NEXT_ANSWER_SHAPE)) {
        return SPISOR_MALFORMED;
    }
    int entered = custom_connector_enter(connector);
    spisor_status status = reply_stream_next(stream, answer);
    if (entered) {
        custom_connector_leave(connector);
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
    const custom_connector *connector = context;
    if (argument == NULL || !spisor_has_shape(argument->size, CANCEL_ARGUMENT_SHAPE)) {
        return spisor_refuse_shape(refusal, "custom-connector's cancel");
    }
    token_table_cancel(connector->calls, argument->token);
    return SPISOR_OK;
}

static spisor_status accounts(void *context, const forebay_connector_accounts_argument *argument,
                              forebay_connector_accounts_answer *answer, spisor_refusal *refusal) {
    const custom_connector *connector = context;
    if (argument == NULL || !spisor_has_shape(argument->size, ACCOUNTS_ARGUMENT_SHAPE) || argument->model == NULL ||
        !SPISOR_IS_EMPTY_ANSWER(answer, ACCOUNTS_ANSWER_SHAPE)) {
        return spisor_refuse_shape(refusal, "custom-connector's accounts");
    }
    if (!custom_connector_enter(connector)) {
        return spisor_refuse(refusal, CONNECTOR_STOPPED_MESSAGE, NULL);
    }
    spisor_status status = listed_accounts_fill(&connector->hooks, argument->model, answer, refusal);
    custom_connector_leave(connector);
    return status;
}

static void release_accounts_answer(void *context, forebay_connector_accounts_answer *answer) {
    (void)context;
    if (answer != NULL && spisor_has_shape(answer->size, ACCOUNTS_ANSWER_SHAPE)) {
        listed_accounts_release(answer);
    }
}

static void describe(custom_connector *connector) {
    forebay_connector_definition *definition = &connector->definition;
    definition->size = (uint32_t)sizeof *definition;
    definition->context = connector;
    definition->models = models;
    definition->handle = handle;
    definition->next = next;
    definition->release_stream = release_stream;
    definition->release_models_answer = release_models_answer;
    definition->release_handle_answer = release_handle_answer;
    definition->release_refusal = spisor_release_refusal;
    definition->cancel = cancel;
    definition->cancel_next = cancel;
    definition->accounts = accounts;
    definition->release_accounts_answer = release_accounts_answer;
}

custom_connector *custom_connector_open(const connector_hooks *hooks) {
    custom_connector *connector = spisor_memory_allocate_zeroed(1, sizeof *connector);
    if (connector == NULL) {
        return NULL;
    }
    connector->hooks = *hooks;
    connector->calls = token_table_create(hooks->http);
    connector->lowered = said_once_create();
    connector->notes = said_once_create();
    connector->warned = said_once_create();
    connector->refused = refused_thinking_create();
    int is_listed =
        hooks->services == NULL || service_list_open(hooks->services, &connector->services) != SPISOR_OUT_OF_MEMORY;
    connector->hooks.settings.services = connector->services;
    if (connector->calls == NULL || connector->lowered == NULL || connector->notes == NULL || connector->warned == NULL ||
        connector->refused == NULL || !is_listed) {
        custom_connector_close(connector);
        return NULL;
    }
    describe(connector);
    return connector;
}

void custom_connector_close(custom_connector *connector) {
    if (connector != NULL) {
        said_once_free(connector->lowered);
        said_once_free(connector->notes);
        said_once_free(connector->warned);
        refused_thinking_free(connector->refused);
        token_table_free(connector->calls);
        service_list_free(connector->services);
        spisor_memory_release(connector);
    }
}
