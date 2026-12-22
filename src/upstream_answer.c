#include "upstream_answer.h"

#include <string.h>

#include "answer_shape.h"
#include "forebay/reply.h"
#include "reply_stream.h"
#include "secret_text.h"
#include "spisor/allocation.h"
#include "text.h"

#define BAD_ANSWER_STATUS 502

/** A decoded response: the IR the answer points at first, then what holds everything it points at. */
typedef struct served_response {
    forebay_ir_response response;
    wire_codec codec;
    wire_response decoded;
} served_response;

void upstream_answer_release_response(const forebay_ir_response *response) {
    served_response *served = (served_response *)response;
    if (served != NULL) {
        served->codec.format->release_response(served->codec.service, &served->decoded);
        spisor_memory_release(served);
    }
}

static spisor_status answer_unusable(serving *request, const char *why) {
    own_failure failure = {BAD_ANSWER_STATUS, FOREBAY_REPLY_PROVIDER_FAILURE, NULL, {0, 0}};
    return serving_answer_about_endpoint(request, failure, "custom-provider: the answer of endpoint ", why);
}

static spisor_status answer_stream(serving *request) {
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    forebay_provider_stream *stream = NULL;
    const reply_source source = {&request->call, request->codec, &request->key, request->settings.body_limit};
    spisor_status status = reply_stream_open(&source, &stream, &refusal);
    if (status == SPISOR_OK) {
        request->answer->kind = FOREBAY_PROVIDER_HANDLE_STREAM;
        request->answer->stream = stream;
    } else if (serving_is_refusal(status)) {
        status = serving_answer_thrown(request, refusal.detail);
    }
    spisor_refusal_release(&refusal);
    return status;
}

/** The headers the answer sent of those asked for, into `sent`, which has room for them all; how many. */
static size_t sent_headers(const runtime_http_response *response, forebay_pair *sent) {
    size_t count = 0;
    for (size_t index = 0; index < response->header_count; index++) {
        if (response->headers[index].value != NULL) {
            sent[count].name = response->headers[index].name;
            sent[count++].value = response->headers[index].value;
        }
    }
    return count;
}

/** Hands on the failure, whose body it takes. */
static spisor_status answer_failure(serving *request, upstream_failure *failure) {
    endpoint_report verdict;
    double now = request->provider->hooks.now();
    if (failure_verdict(&request->provider->hooks.formats, failure, now, &verdict) != SPISOR_OK) {
        spisor_memory_release(failure->body);
        return SPISOR_OUT_OF_MEMORY;
    }
    serving_report(request, &verdict);
    request->answer->kind = FOREBAY_PROVIDER_HANDLE_FAILURE;
    request->answer->failure =
        failure_of_upstream(failure, serving_retry_until(verdict.has_reset_at, verdict.reset_at, now), request->key);
    return request->answer->failure == NULL ? SPISOR_OUT_OF_MEMORY : SPISOR_OK;
}

/** Answers with what the body decodes to, or as not in its format. */
static spisor_status answer_decoded(serving *request, const upstream_body *body) {
    served_response *served = spisor_memory_allocate_zeroed(1, sizeof *served);
    if (served == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    wire_piece whole = {(const uint8_t *)body->bytes, body->length, 1};
    served->codec = request->codec;
    spisor_status status =
        served->codec.format->decode_response(served->codec.service, &whole, &served->decoded, NULL);
    if (status == SPISOR_OK) {
        served->response = *served->decoded.response;
        request->answer->kind = FOREBAY_PROVIDER_HANDLE_RESPONSE;
        request->answer->response = &served->response;
        return SPISOR_OK;
    }
    upstream_answer_release_response(&served->response);
    return serving_is_refusal(status) ? answer_unusable(request, " is not in its format") : status;
}

/** Hands on the body as the upstream's failure of `status`, whose body it takes whatever is answered. */
static spisor_status answer_upstream_failure(serving *request, int64_t status, upstream_body *body) {
    const runtime_http_response *response = &request->call.response;
    forebay_pair *headers = spisor_memory_allocate_zeroed(response->header_count + 1, sizeof *headers);
    upstream_failure failure = {status, headers, 0, body->bytes};
    body->bytes = NULL;
    if (headers == NULL) {
        spisor_memory_release(failure.body);
        return SPISOR_OUT_OF_MEMORY;
    }
    failure.header_count = sent_headers(response, headers);
    spisor_status answered = answer_failure(request, &failure);
    spisor_memory_release(headers);
    return answered;
}

/** Answers with the whole body of a 2xx: what it decodes to, the failure an error inside it is, or a 502. */
static spisor_status answer_body(serving *request, upstream_body *body) {
    int64_t status = 0;
    switch (answer_shape_of(request->codec.format, body->bytes, body->length, &status)) {
    case ANSWER_FITS:
        if (secret_is_long(request->key)) {
            secret_hide(body->bytes, request->key);
        }
        return answer_decoded(request, body);
    case ANSWER_IS_ERROR:
        return answer_upstream_failure(request, status, body);
    case ANSWER_IS_OTHER:
        return answer_unusable(request, " is not in its format");
    default:
        return SPISOR_OUT_OF_MEMORY;
    }
}

static spisor_status answer_whole(serving *request) {
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    upstream_body body;
    spisor_status status = SPISOR_OUT_OF_MEMORY;
    switch (upstream_call_read_whole(&request->call, request->settings.body_limit, &body, &refusal)) {
    case UPSTREAM_READ_WHOLE:
        status = answer_body(request, &body);
        break;
    case UPSTREAM_READ_OVER_LIMIT:
        status = answer_unusable(request, " is longer than the body_limit_bytes setting");
        break;
    case UPSTREAM_READ_BROKEN:
        status = serving_answer_unreached(request, &refusal);
        break;
    default:
        break;
    }
    spisor_memory_release(body.bytes);
    spisor_refusal_release(&refusal);
    return status;
}

/** The upstream's own failure, its body cut at the limit or where it broke off, unless the call was cancelled. */
static spisor_status answer_refused(serving *request) {
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    upstream_body body;
    spisor_status status = SPISOR_OUT_OF_MEMORY;
    upstream_call_read_whole(&request->call, request->settings.body_limit, &body, &refusal);
    if (body.bytes != NULL) {
        status = upstream_call_cancelled(&request->call)
                     ? serving_answer_unreached(request, &refusal)
                     : answer_upstream_failure(request, request->call.response.status, &body);
    }
    spisor_memory_release(body.bytes);
    spisor_refusal_release(&refusal);
    return status;
}

/** Whether the answer says it is a whole body, as a server that ignores `stream`, or a page in between, sends. */
static int says_it_is_whole(const runtime_http_response *response) {
    static const char *const WHOLE_TYPES[] = {"application/json", "text/html"};
    for (size_t index = 0; index < response->header_count; index++) {
        const char *type = response->headers[index].value;
        for (size_t whole = 0; type != NULL && whole < sizeof WHOLE_TYPES / sizeof WHOLE_TYPES[0]; whole++) {
            if (strcmp(response->headers[index].name, CONTENT_TYPE_HEADER) == 0 &&
                text_starts_with(type, WHOLE_TYPES[whole])) {
                return 1;
            }
        }
    }
    return 0;
}

spisor_status upstream_answer(serving *request) {
    const runtime_http_response *response = &request->call.response;
    if (response->status < 200 || response->status > 299) {
        return answer_refused(request);
    }
    return request->argument->request->stream == 1 && !says_it_is_whole(response) ? answer_stream(request)
                                                                                  : answer_whole(request);
}
