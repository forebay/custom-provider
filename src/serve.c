#include "serve.h"

#include <stdio.h>
#include <string.h>

#include "endpoint_keys.h"
#include "endpoint_origin.h"
#include "endpoint_pause.h"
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
#define KEY_REFUSED_STATUS 401
#define MOMENT_MILLISECONDS 5000
#define NO_CREDIT_STATUS 402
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

/** Logs the line, which it frees, NULL for one memory ran out for. */
static void log_line(const serving *request, provider_log_level level, char *line) {
    const provider_hooks *hooks = &request->provider->hooks;
    if (line != NULL) {
        hooks->log(hooks->log_data, level, line);
    }
    spisor_memory_release(line);
}

/** A line about the model the application asked for. */
static char *line_about_model(const serving *request, const char *before, const char *after) {
    return text_line_about(before, request->argument->request->model, after);
}

/** log_line for a line that is said only once. */
static void log_once(const serving *request, char *line) {
    if (line == NULL || said_once_is_first(request->provider->notes, line)) {
        log_line(request, PROVIDER_LOG_INFO, line);
    } else {
        spisor_memory_release(line);
    }
}

static void log_left_out(const serving *request) {
    if (request->body.left_out != NULL) {
        char *what = text_joined(" without what the ", request->codec.format->name,
                                 " format has no place for or cannot use: ", request->body.left_out, NULL);
        log_once(request, what == NULL ? NULL : line_about_model(request, "custom-provider asks ", what));
        spisor_memory_release(what);
    }
}

/** Encodes the request without the thinking refused so far, sends it and answers; one its format cannot hold answers a 400. */
static spisor_status encode_and_send(serving *request, const forebay_ir_request *asked) {
    uint64_t refused[REFUSED_THINKING_MOST + 1];
    size_t refused_count = refused_thinking_copy(request->provider->refused, refused);
    refused[refused_count] = request->blamed;
    const wire_asking asking = {request->origin, refused, refused_count + 1,
                                endpoint_takes_sampling(request->resolution.endpoint, asked->model)};
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    request->codec = wire_codec_of(&request->provider->hooks.formats, request->resolution.endpoint->format);
    spisor_status status =
        request->codec.format->encode_request(request->codec.service, asked, &asking, &request->body, &refusal);
    if (status == SPISOR_OK) {
        log_left_out(request);
        status = send_encoded(request);
    } else if (serving_is_refusal(status)) {
        status = answer_invalid(request, refusal.detail != NULL
                                             ? refusal.detail
                                             : "custom-provider: the request does not fit the provider's format");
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
    char *line = line_about_model(request, "custom-provider asks ", limits);
    if (line != NULL && said_once_is_first(request->provider->lowered, asked->model)) {
        hooks->log(hooks->log_data, PROVIDER_LOG_INFO, line);
    }
    spisor_memory_release(line);
}

/** Whether the request was answered with what the model said. */
static int is_answered(const serving *request) {
    return request->answer->kind == FOREBAY_PROVIDER_HANDLE_RESPONSE ||
           request->answer->kind == FOREBAY_PROVIDER_HANDLE_STREAM;
}

/**
 * Sends the request again without the thinking the endpoint refused, which no later request gives back either once this
 * one is answered: refused as well, it shows that the thinking was not why.
 */
static spisor_status send_without_thinking(serving *request, const forebay_ir_request *asked) {
    log_line(request, PROVIDER_LOG_WARNING,
             line_about_model(request, "custom-provider asks ",
                              " again without its earlier thinking, which the provider could not read"));
    request->blamed = request->body.last_sealed;
    upstream_call_forget_answer(&request->call);
    upstream_request_release(&request->request);
    request->codec.format->release_body(request->codec.service, &request->body);
    spisor_status status = encode_and_send(request, asked);
    if (status == SPISOR_OK && is_answered(request)) {
        refused_thinking_note(request->provider->refused, request->blamed);
    }
    return status;
}

static spisor_status send_to_account(serving *request, const forebay_ir_request *asked) {
    const endpoint *served = request->resolution.endpoint;
    char *address = NULL;
    if (!endpoint_origin(served->base_url, &address)) {
        return SPISOR_OUT_OF_MEMORY;
    }
    request->origin = text_joined(served->id, "/", request->account, "/", request->resolution.model, " at ",
                                  address == NULL ? "" : address, NULL);
    spisor_memory_release(address);
    if (request->origin == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    spisor_status status = encode_and_send(request, asked);
    return status == SPISOR_OK && request->is_thinking_refused ? send_without_thinking(request, asked) : status;
}

/** The members of the caller's request its size reaches, the others empty. */
static forebay_ir_request known_request(const forebay_ir_request *given) {
    forebay_ir_request known;
    memset(&known, 0, sizeof known);
    memcpy(&known, given, given->size < sizeof known ? given->size : sizeof known);
    known.size = (uint32_t)sizeof known;
    return known;
}

/**
 * The request as the upstream is asked it: under the model's own name, for no more than the model writes, with an effort
 * it takes, and in the endpoint's dialect.
 */
static spisor_status send_as_asked(serving *request) {
    forebay_ir_request upstream = known_request(request->argument->request);
    older_dialect older = {{0}, NULL};
    upstream.model = request->resolution.model;
    const endpoint *served = request->resolution.endpoint;
    forebay_ir_thinking thinking;
    if (output_limit_ask(&upstream, endpoint_most_output(served, upstream.model), served->format, &thinking)) {
        log_lowered(request, upstream.max_tokens);
    }
    const effort_list efforts = endpoint_efforts(served, upstream.model);
    if (effort_ask(&upstream, &efforts, served->format)) {
        log_once(request, line_about_model(request, "custom-provider does not send ",
                                           " an effort: name the ones it takes as efforts in the endpoints setting"));
    }
    if (endpoint_is_older(served) && !older_dialect_ask(&upstream, &older)) {
        return SPISOR_OUT_OF_MEMORY;
    }
    spisor_status status = send_to_account(request, &upstream);
    spisor_memory_release(older.entries);
    return status;
}

/** Answers a limited endpoint without sending, with the time it frees, on which routing moves to the next provider. */
static spisor_status answer_limited(serving *request, const endpoint_claim *claim) {
    failure_retry retry = serving_retry_until(1, claim->available_at, request->now);
    own_failure cooling = {RATE_LIMITED_STATUS, FOREBAY_REPLY_RATE_LIMITED, NULL, retry};
    return serving_answer_about_endpoint(request, cooling, "custom-provider: provider ", " is cooling down");
}

/** Answers a refused account as its endpoint's own refusal is handed on, so one wrong key has one outcome whenever it is asked. */
static spisor_status answer_refused(serving *request, const endpoint_claim *claim) {
    failure_retry retry = serving_retry_until(1, claim->available_at, request->now);
    int has_no_credit = claim->refused_status == NO_CREDIT_STATUS;
    own_failure refused = {has_no_credit ? NO_CREDIT_STATUS : KEY_REFUSED_STATUS, FOREBAY_REPLY_API_ERROR, NULL, retry};
    const char *why = has_no_credit
                          ? " has no credit left: top it up at the vendor, then use the try-again action, or wait ten minutes"
                          : " just refused the key: set another with the set-key action";
    return serving_answer_about_endpoint(request, refused, "custom-provider: provider ", why);
}

/** The user paused the endpoint, which only its resume ends. */
static spisor_status answer_paused(serving *request) {
    own_failure paused = {UNAVAILABLE_STATUS, FOREBAY_REPLY_PROVIDER_FAILURE, NULL, {0, 0}};
    return serving_answer_about_endpoint(request, paused, "custom-provider: provider ",
                                         " is paused: resume it with the resume action");
}

static spisor_status answer_without_key(serving *request) {
    own_failure failure = {NO_KEY_STATUS, FOREBAY_REPLY_API_ERROR, NULL, {0, 0}};
    return serving_answer_about_endpoint(request, failure, "custom-provider: provider ",
                                         " has no usable API key for its base URL: set one with the set-key action");
}

/** @implNote The time is read under the lock: another's claim made while it waited would look like a clock set back. */
static spisor_status claim_account(serving *request, const char *account, endpoint_claim *claim, spisor_refusal *refusal) {
    const endpoint_accounts *accounts = &request->provider->hooks.accounts;
    const char *id = request->resolution.endpoint->id;
    const lock_waiter waiter = serving_waiter(request);
    patient_lock *lock = NULL;
    spisor_status status = endpoint_accounts_lock(accounts, id, &waiter, &lock, refusal);
    if (status == SPISOR_OK) {
        request->now = request->provider->hooks.now();
        status = endpoint_accounts_claim(accounts, id, account, request->resolution.model, request->now, claim, refusal);
        request->key_set_at = claim->set_at;
    }
    patient_lock_release(lock);
    return status;
}

/** Whether `claim` says more of why the endpoint cannot serve than `told`: a limit first, then who frees first. */
static int tells_more(const endpoint_claim *claim, const endpoint_claim *told) {
    int is_limit = claim->refused_status == 0;
    if (!claim->knows_available_at || !told->knows_available_at) {
        return claim->knows_available_at;
    }
    return is_limit == (told->refused_status == 0) ? claim->available_at < told->available_at : is_limit;
}

/** The account the caller names, NULL for none and for an argument whose size ends before it. */
static const char *asked_account(const forebay_provider_handle_argument *argument) {
    return spisor_has_shape(argument->size, SPISOR_SHAPE_THROUGH(forebay_provider_handle_argument, account))
               ? argument->account
               : NULL;
}

/**
 * Whether the account's limit ends in a moment, so that the request is to wait for it.
 *
 * @implNote Another account has the whole conversation to read anew, for every window and subagent that asks meanwhile. routing
 * waits as long as this at most.
 */
static int is_all_but_free(const endpoint_claim *claim, double now) {
    return claim->knows_available_at && claim->refused_status == 0 && claim->available_at - now <= MOMENT_MILLISECONDS;
}

/** Reads the account's key and claims it, the request's from then on when it may be used; `resting` keeps why not. */
static spisor_status take_account(serving *request, const char *account, endpoint_claim *resting, spisor_refusal *refusal) {
    endpoint_claim claim = {0};
    spisor_status status = endpoint_key_read(request->provider->hooks.secrets, request->resolution.endpoint, account,
                                             &request->key, refusal);
    if (status == SPISOR_OK && text_is_visible(request->key)) {
        status = claim_account(request, account, &claim, refusal);
    }
    if (status == SPISOR_OK && claim.available) {
        request->account = account;
        return status;
    }
    if (asked_account(request->argument) == NULL && is_all_but_free(&claim, request->now)) {
        request->awaited = account;
    }
    if (request->awaited != NULL || tells_more(&claim, resting)) {
        *resting = claim;
    }
    endpoint_key_release(request->key);
    request->key = NULL;
    return status == SPISOR_NONE ? SPISOR_OK : status;
}

/** Takes the first account that may be used now or in a moment, or the one the caller names alone. */
static spisor_status take_first_free(serving *request, endpoint_claim *resting, spisor_refusal *refusal) {
    const char *asked = asked_account(request->argument);
    spisor_status status = SPISOR_OK;
    for (size_t index = 0; status == SPISOR_OK && request->account == NULL && request->awaited == NULL &&
                           index < request->accounts.count;
         index++) {
        const char *id = request->accounts.items[index].id;
        if (asked == NULL || strcmp(asked, id) == 0) {
            status = take_account(request, id, resting, refusal);
        }
    }
    return status;
}

static spisor_status answer_untaken(serving *request, const endpoint_claim *resting) {
    if (!resting->knows_available_at) {
        return answer_without_key(request);
    }
    return resting->refused_status != 0 ? answer_refused(request, resting) : answer_limited(request, resting);
}

static int reaches_account(const forebay_provider_handle_answer *answer) {
    return spisor_has_shape(answer->size, SPISOR_SHAPE_THROUGH(forebay_provider_handle_answer, account));
}

/**
 * Names the account that is asked or waited for, so the caller can go on with another.
 *
 * @implNote Before it is asked, since an answer that holds a stream cannot be taken back once memory runs out.
 */
static spisor_status name_account(const serving *request) {
    const char *named = request->account != NULL ? request->account : request->awaited;
    if (named == NULL || !reaches_account(request->answer)) {
        return SPISOR_OK;
    }
    request->answer->account = spisor_memory_duplicate_text(named);
    return request->answer->account == NULL ? SPISOR_OUT_OF_MEMORY : SPISOR_OK;
}

static spisor_status serve_unpaused(serving *request, spisor_refusal *refusal) {
    const provider_hooks *hooks = &request->provider->hooks;
    endpoint_claim resting = {0};
    spisor_status status = endpoint_accounts_list(&hooks->accounts, request->resolution.endpoint->id, hooks->now(),
                                                  &request->accounts, refusal);
    if (status == SPISOR_OK) {
        endpoint_accounts_look_at_model(&request->accounts, request->resolution.model);
        status = take_first_free(request, &resting, refusal);
    }
    if (status == SPISOR_OK) {
        status = name_account(request);
    }
    if (status != SPISOR_OK) {
        return status;
    }
    return request->account != NULL ? send_as_asked(request) : answer_untaken(request, &resting);
}

static spisor_status serve_begun(serving *request) {
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    int paused = 0;
    spisor_status status =
        endpoint_pause_read(&request->provider->hooks.accounts, request->resolution.endpoint->id, &paused, &refusal);
    if (status == SPISOR_OK) {
        status = paused ? answer_paused(request) : serve_unpaused(request, &refusal);
    }
    if (serving_is_refusal(status)) {
        status = serving_answer_unreached(request, &refusal);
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
    spisor_memory_release(request->origin);
    endpoint_accounts_free(&request->accounts);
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
    if (reaches_account(answer)) {
        spisor_memory_release((char *)answer->account);
        answer->account = NULL;
    }
}
