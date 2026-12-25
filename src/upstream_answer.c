#include "upstream_answer.h"

#include <string.h>

#include "answer_shape.h"
#include "forebay/reply.h"
#include "reply_stream.h"
#include "spisor/allocation.h"

#define BAD_ANSWER_STATUS 502
#define BAD_REQUEST_STATUS 400
/** What a vendor calls the thinking it sealed, in the code or the message of its refusal. */
#define SEALED_THINKING "encrypted_content"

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
    return serving_answer_about_provider(request, failure, "custom-connector: the answer of provider ", why);
}

static reply_source source_of(serving *request) {
    const reply_source source = {&request->call, request->codec, &request->key, &request->origin,
                                 request->settings.body_limit};
    return source;
}

/** Answers with the stream when it opened, else saying why it did not. */
static spisor_status answer_opened(serving *request, spisor_status opened, forebay_connector_stream *stream,
                                   const char *why) {
    if (opened == SPISOR_OK) {
        request->answer->kind = FOREBAY_CONNECTOR_HANDLE_STREAM;
        request->answer->stream = stream;
    }
    return serving_is_refusal(opened) ? serving_answer_thrown(request, why) : opened;
}

static spisor_status answer_stream(serving *request) {
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    forebay_connector_stream *stream = NULL;
    const reply_source source = source_of(request);
    spisor_status status = reply_stream_open(&source, &stream, &refusal);
    status = answer_opened(request, status, stream, refusal.detail);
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
    provider_report verdict;
    double now = request->connector->hooks.now();
    if (failure_verdict(&request->connector->hooks.formats, failure, now, &verdict) != SPISOR_OK) {
        spisor_memory_release(failure->body);
        return SPISOR_OUT_OF_MEMORY;
    }
    verdict.model = request->resolution.model;
    serving_report(request, &verdict);
    failure->status = failure_status_told(&verdict);
    request->answer->kind = FOREBAY_CONNECTOR_HANDLE_FAILURE;
    request->answer->failure =
        failure_of_upstream(failure, serving_retry_until(verdict.has_reset_at, verdict.reset_at, now), request->key);
    return request->answer->failure == NULL ? SPISOR_OUT_OF_MEMORY : SPISOR_OK;
}

static spisor_status answer_response(serving *request, wire_response *decoded) {
    served_response *served = spisor_memory_allocate_zeroed(1, sizeof *served);
    if (served == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    served->codec = request->codec;
    served->decoded = *decoded;
    memset(decoded, 0, sizeof *decoded);
    served->response = *served->decoded.response;
    request->answer->kind = FOREBAY_CONNECTOR_HANDLE_RESPONSE;
    request->answer->response = &served->response;
    return SPISOR_OK;
}

/** @implNote Events, since a proxy writes a RESPONSE as plain JSON, which a client waiting for a stream cannot read. */
static spisor_status answer_as_stream(serving *request, wire_response *decoded) {
    forebay_connector_stream *stream = NULL;
    const reply_source source = source_of(request);
    spisor_status status = reply_stream_of_answer(&source, decoded, &stream);
    return answer_opened(request, status, stream, "its whole answer cannot be told as a stream");
}

static int asks_for_stream(const serving *request) {
    return request->argument->request->stream == 1;
}

/** Answers with what the body decodes to, or as not in its format. */
static spisor_status answer_decoded(serving *request, const upstream_body *body) {
    const wire_codec codec = request->codec;
    wire_piece whole = {(const uint8_t *)body->bytes, body->length, 1, request->origin};
    wire_response decoded;
    memset(&decoded, 0, sizeof decoded);
    spisor_status status = codec.format->decode_response(codec.service, &whole, &decoded, NULL);
    if (serving_is_refusal(status)) {
        return answer_unusable(request, " is not in its format");
    }
    if (status == SPISOR_OK) {
        status = asks_for_stream(request) ? answer_as_stream(request, &decoded) : answer_response(request, &decoded);
    }
    codec.format->release_response(codec.service, &decoded);
    return status;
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

/**
 * Whether the provider refused the request for thinking given back to it.
 *
 * @implNote OpenAI answers with the code `invalid_encrypted_content`, xAI with a message naming `encrypted_content`.
 */
static int refuses_thinking(const serving *request, const upstream_body *body) {
    return request->blamed == 0 && request->body.last_sealed != 0 &&
           request->call.response.status == BAD_REQUEST_STATUS &&
           strstr(body->bytes, SEALED_THINKING) != NULL;
}

/** Hands on the refusal, unless it is of thinking the provider could not read, which is left for another try. */
static spisor_status take_refusal(serving *request, upstream_body *body) {
    if (refuses_thinking(request, body)) {
        request->is_thinking_refused = 1;
        return SPISOR_OK;
    }
    return answer_upstream_failure(request, request->call.response.status, body);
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
                     : take_refusal(request, &body);
    }
    spisor_memory_release(body.bytes);
    spisor_refusal_release(&refusal);
    return status;
}

/** Whether an answer that begins with `first`, 0 for one that is empty, is a whole body: JSON, a page or nothing. */
static int begins_whole(char first) {
    return first == '\0' || first == '{' || first == '[' || first == '<';
}

/**
 * Answers by what came: a server that ignores `stream` sends JSON for one, and a page in between HTML.
 *
 * @implNote No line of an event stream begins as those do, while some servers send events as `application/json`.
 */
static spisor_status answer_success(serving *request) {
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    char first = '\0';
    spisor_status status = upstream_call_peek(&request->call, &first, &refusal);
    if (status == SPISOR_OK) {
        status = asks_for_stream(request) && !begins_whole(first) ? answer_stream(request) : answer_whole(request);
    } else if (serving_is_refusal(status)) {
        status = serving_answer_unreached(request, &refusal);
    }
    spisor_refusal_release(&refusal);
    return status;
}

spisor_status upstream_answer(serving *request) {
    int64_t status = request->call.response.status;
    return status < 200 || status > 299 ? answer_refused(request) : answer_success(request);
}
