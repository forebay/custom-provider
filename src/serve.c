#include "serve.h"

#include <stdio.h>
#include <string.h>

#include "endpoint_keys.h"
#include "forebay/reply.h"
#include "older_dialect.h"
#include "output_limit.h"
#include "serving.h"
#include "spisor/allocation.h"
#include "spisor/definition.h"
#include "text.h"
#include "upstream_answer.h"

#define INVALID_REQUEST_STATUS 400
#define NO_KEY_STATUS 401
#define GONE_STATUS 410
#define RATE_LIMITED_STATUS 429
#define UNAVAILABLE_STATUS 503
#define LOWERED_BYTES 128

static spisor_status answer_invalid(serving *request, const char *why) {
    own_failure failure = {INVALID_REQUEST_STATUS, FOREBAY_REPLY_INVALID_REQUEST, why, {0, 0}};
    return serving_answer_failure(request, &failure);
}

/** @implNote Routing asks for the models anew at a 410, which it else does once an hour, and goes on with what is offered then. */
static spisor_status answer_gone(serving *request) {
    own_failure failure = {GONE_STATUS, FOREBAY_REPLY_API_ERROR, request->resolution.problem, {0, 0}};
    return serving_answer_failure(request, &failure);
}

/** The token lies past the first shape, so an argument whose size does not reach it carries token 0. */
static uint64_t token_of(const forebay_provider_handle_argument *argument) {
    return spisor_has_shape(argument->size, SPISOR_SHAPE_THROUGH(forebay_provider_handle_argument, token))
               ? argument->token
               : 0;
}

static int build_request(serving *request) {
    upstream_target target;
    target.endpoint = request->resolution.endpoint;
    target.model = request->resolution.model;
    target.stream = request->argument->request->stream == 1;
    target.key = request->key;
    target.client_headers = request->argument->headers;
    target.client_header_count = request->argument->header_count;
    return upstream_request_build(&target, &request->request);
}

static spisor_status send_encoded(serving *request) {
    if (!build_request(request)) {
        return SPISOR_OUT_OF_MEMORY;
    }
    const upstream_sending sending = {&request->body, request->settings.idle_milliseconds,
                                      request->settings.request_milliseconds,
                                      request->resolution.endpoint->id};
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    spisor_status status = upstream_call_open(&request->call, &request->request, &sending, &refusal);
    if (status == SPISOR_OK) {
        status = upstream_answer(request);
    } else if (serving_is_refusal(status)) {
        status = serving_answer_unreached(request, &refusal);
    }
    spisor_refusal_release(&refusal);
    return status;
}

/** Encodes the request, sends it and answers; one its format cannot hold answers a 400. */
static spisor_status encode_and_send(serving *request, const forebay_ir_request *asked) {
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    request->codec = wire_codec_of(&request->provider->hooks.formats, request->resolution.endpoint->format);
    spisor_status status =
        request->codec.format->encode_request(request->codec.service, asked, &request->body, &refusal);
    if (status == SPISOR_OK) {
        status = send_encoded(request);
    } else if (serving_is_refusal(status)) {
        status = answer_invalid(request, refusal.detail != NULL
                                             ? refusal.detail
                                             : "custom-provider: the request does not fit the endpoint's format");
    }
    spisor_refusal_release(&refusal);
    return status;
}

static void log_lowered(const serving *request, uint64_t most) {
    const provider_hooks *hooks = &request->provider->hooks;
    const forebay_ir_request *asked = request->argument->request;
    char limits[LOWERED_BYTES];
    snprintf(limits, sizeof limits,
             " for at most %llu tokens, its stated output, where an application asked for %llu",
             (unsigned long long)most, (unsigned long long)asked->max_tokens);
    char *line = text_joined("custom-provider asks ", asked->model, limits, NULL);
    if (line != NULL && said_once_is_first(request->provider->lowered, asked->model)) {
        hooks->log(hooks->log_data, PROVIDER_LOG_INFO, line);
    }
    spisor_memory_release(line);
}

/**
 * The request as the upstream is asked it: under the model's own name, for no more than the model writes, and in the
 * endpoint's dialect.
 */
static spisor_status send_as_asked(serving *request) {
    forebay_ir_request upstream = *request->argument->request;
    older_dialect older = {{0}, NULL};
    upstream.size = (uint32_t)sizeof upstream;
    upstream.model = request->resolution.model;
    const endpoint *served = request->resolution.endpoint;
    forebay_ir_thinking thinking;
    if (output_limit_ask(&upstream, endpoint_most_output(served, upstream.model), served->format, &thinking)) {
        log_lowered(request, upstream.max_tokens);
    }
    if (endpoint_is_older(served) && !older_dialect_ask(&upstream, &older)) {
        return SPISOR_OUT_OF_MEMORY;
    }
    spisor_status status = encode_and_send(request, &upstream);
    spisor_memory_release(older.entries);
    return status;
}

/** Answers a limited key without sending, with the time it frees, on which routing moves to the next provider. */
static spisor_status answer_limited(serving *request, const endpoint_claim *claim) {
    failure_retry retry = serving_retry_until(1, claim->available_at, request->now);
    own_failure cooling = {RATE_LIMITED_STATUS, FOREBAY_REPLY_RATE_LIMITED, NULL, retry};
    return serving_answer_about_endpoint(request, cooling, "custom-provider: endpoint ", " is cooling down");
}

/** Answers a refused key with the status its endpoint did, so one wrong key has one outcome whenever it is asked. */
static spisor_status answer_refused_key(serving *request, const endpoint_claim *claim) {
    failure_retry retry = serving_retry_until(1, claim->available_at, request->now);
    own_failure refused = {claim->refused_status, FOREBAY_REPLY_API_ERROR, NULL, retry};
    return serving_answer_about_endpoint(request, refused, "custom-provider: endpoint ",
                                         " just refused the key: set another with the set-key action");
}

static spisor_status answer_cooling(serving *request, const endpoint_claim *claim) {
    return claim->refused_status != 0 ? answer_refused_key(request, claim) : answer_limited(request, claim);
}

/** The user paused the endpoint, which only its resume ends. */
static spisor_status answer_paused(serving *request) {
    own_failure paused = {UNAVAILABLE_STATUS, FOREBAY_REPLY_PROVIDER_FAILURE, NULL, {0, 0}};
    return serving_answer_about_endpoint(request, paused, "custom-provider: endpoint ",
                                         " is paused: resume it with the resume action");
}

static spisor_status serve_claim(serving *request, const endpoint_claim *claim) {
    if (claim->available) {
        return send_as_asked(request);
    }
    return claim->knows_available_at ? answer_cooling(request, claim) : answer_paused(request);
}

/** @implNote The time is read under the lock: another's claim made while it waited would look like a clock set back. */
static spisor_status claim_key(serving *request, endpoint_claim *claim, spisor_refusal *refusal) {
    const endpoint_accounts *accounts = &request->provider->hooks.accounts;
    const char *id = request->resolution.endpoint->id;
    const lock_waiter waiter = serving_waiter(request);
    patient_lock *lock = NULL;
    spisor_status status = endpoint_accounts_lock(accounts, id, &waiter, &lock, refusal);
    if (status == SPISOR_OK) {
        request->now = request->provider->hooks.now();
        status = endpoint_accounts_claim(accounts, id, request->now, claim, refusal);
        request->key_set_at = claim->set_at;
    }
    patient_lock_release(lock);
    return status;
}

static spisor_status claim_and_send(serving *request) {
    endpoint_claim claim;
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    spisor_status status = claim_key(request, &claim, &refusal);
    if (status == SPISOR_OK) {
        status = serve_claim(request, &claim);
    } else if (serving_is_refusal(status)) {
        status = serving_answer_unreached(request, &refusal);
    }
    spisor_refusal_release(&refusal);
    return status;
}

static spisor_status answer_without_key(serving *request) {
    own_failure failure = {NO_KEY_STATUS, FOREBAY_REPLY_API_ERROR, NULL, {0, 0}};
    return serving_answer_about_endpoint(request, failure, "custom-provider: endpoint ",
                                         " has no usable API key for its base URL: set one with the set-key action");
}

static spisor_status serve_begun(serving *request) {
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    spisor_status status = endpoint_key_read(request->provider->hooks.secrets, request->resolution.endpoint,
                                             &request->key, &refusal);
    if (status == SPISOR_NONE || (status == SPISOR_OK && !text_is_visible(request->key))) {
        status = answer_without_key(request);
    } else if (status == SPISOR_OK) {
        status = claim_and_send(request);
    } else if (serving_is_refusal(status)) {
        status = serving_answer_thrown(request, refusal.detail);
    }
    spisor_refusal_release(&refusal);
    return status;
}

/** @implNote Begun before anything is waited for, so a cancel of the token ends the wait for the lock too. */
static spisor_status serve_endpoint(serving *request) {
    const custom_provider *provider = request->provider;
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    spisor_status status = upstream_call_begin(&request->call, provider->hooks.http, provider->calls,
                                               token_of(request->argument), &refusal);
    if (status == SPISOR_OK) {
        status = serve_begun(request);
    } else if (serving_is_refusal(status)) {
        status = serving_answer_thrown(request, refusal.detail);
    }
    spisor_refusal_release(&refusal);
    return status;
}

static spisor_status resolve_and_serve(serving *request) {
    if (!endpoint_resolve(&request->settings.endpoints, request->argument->request->model, &request->resolution)) {
        return SPISOR_OUT_OF_MEMORY;
    }
    if (request->resolution.is_gone) {
        return answer_gone(request);
    }
    return request->resolution.endpoint != NULL ? serve_endpoint(request)
                                                : answer_invalid(request, request->resolution.problem);
}

static void release_serving(serving *request) {
    upstream_call_close(&request->call);
    upstream_request_release(&request->request);
    if (request->codec.format != NULL) {
        request->codec.format->release_body(request->codec.service, &request->body);
    }
    endpoint_key_release(request->key);
    spisor_memory_release(request->resolution.problem);
    provider_settings_release(&request->settings);
}

spisor_status serve_request(const custom_provider *provider, const forebay_provider_handle_argument *argument,
                            forebay_provider_handle_answer *answer) {
    serving request;
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    memset(&request, 0, sizeof request);
    request.provider = provider;
    request.argument = argument;
    request.answer = answer;
    spisor_status status = provider_settings_read(&provider->hooks.settings, provider->hooks.http, &request.settings,
                                                  &refusal);
    if (status == SPISOR_OK) {
        status = resolve_and_serve(&request);
    } else if (serving_is_refusal(status)) {
        status = serving_answer_thrown(&request, refusal.detail);
    }
    spisor_refusal_release(&refusal);
    release_serving(&request);
    if (status != SPISOR_OK) {
        serve_release(answer);
    }
    return status;
}

spisor_status serve_stopped(forebay_provider_handle_answer *answer) {
    spisor_status status = serving_throw(answer, "", PROVIDER_STOPPED_MESSAGE);
    if (status != SPISOR_OK) {
        serve_release(answer);
    }
    return status;
}

void serve_release(forebay_provider_handle_answer *answer) {
    upstream_answer_release_response(answer->response);
    failure_release(answer->failure);
    answer->kind = 0;
    answer->response = NULL;
    answer->failure = NULL;
    answer->stream = NULL;
    if (spisor_has_shape(answer->size, SPISOR_SHAPE_THROUGH(forebay_provider_handle_answer, message))) {
        spisor_memory_release((char *)answer->message);
        answer->message = NULL;
    }
}
