#include "upstream_call.h"

#include <string.h>

#include "failure.h"
#include "relay.h"
#include "spisor/allocation.h"

#define FIRST_CAPACITY 4096

static spisor_status relayed(const runtime_http *http, spisor_status status, spisor_refusal *given,
                             spisor_refusal *refusal) {
    return relay_refusal(status, given, http->release_refusal, http->context, refusal);
}

spisor_status upstream_call_begin(upstream_call *call, const runtime_http *http, token_table *calls, uint64_t token,
                                  spisor_refusal *refusal) {
    spisor_refusal given = SPISOR_INIT(spisor_refusal);
    call->http = http;
    call->calls = calls;
    spisor_status status = http->open_cancel(http->context, &call->cancel, &given);
    status = relayed(http, status, &given, refusal);
    if (status != SPISOR_OK) {
        return status;
    }
    call->entry = token_table_add(calls, token, call->cancel);
    return call->entry == NULL ? SPISOR_OUT_OF_MEMORY : SPISOR_OK;
}

spisor_status upstream_call_open(upstream_call *call, const upstream_request *request,
                                 const upstream_sending *sending, spisor_refusal *refusal) {
    const char *const secret_lines[] = {request->secret_line};
    runtime_http_request sent = SPISOR_INIT(runtime_http_request);
    spisor_refusal given = SPISOR_INIT(spisor_refusal);
    sent.url = request->url;
    sent.method = request->method;
    if (sending->body != NULL) {
        sent.body = sending->body->bytes;
        sent.body_length = sending->body->length;
        sent.content_type = "application/json";
    }
    sent.header_lines = request->header_lines;
    sent.header_line_count = request->header_line_count;
    sent.secret_header_lines = secret_lines;
    sent.secret_header_line_count = 1;
    sent.idle_milliseconds = sending->idle_milliseconds;
    sent.deadline_milliseconds = sending->deadline_milliseconds;
    sent.cancel = call->cancel;
    sent.route_key = sending->route_key;
    call->response.size = (uint32_t)sizeof call->response;
    const char **names = failure_header_names(&sent.response_header_name_count);
    if (names == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    sent.response_header_names = names;
    spisor_status status = call->http->open(call->http->context, &sent, &call->response, &given);
    spisor_memory_release((void *)names);
    return relayed(call->http, status, &given, refusal);
}

static void release_peeked(upstream_call *call) {
    call->http->release_chunk(call->http->context, &call->peeked);
}

/** How far a reading of an answer's first bytes is, before the first that means something. */
typedef struct preamble {
    size_t marked;
    int in_comment;
} preamble;

/** Whether the next byte of the answer means nothing. */
static int is_preamble(preamble *before, char byte) {
    static const char MARK[] = "\xEF\xBB\xBF";
    if (before->marked < sizeof MARK - 1 && byte == MARK[before->marked]) {
        before->marked++;
        return 1;
    }
    before->marked = sizeof MARK - 1;
    before->in_comment = before->in_comment ? byte != '\n' : byte == ':';
    return before->in_comment || byte == ' ' || byte == '\t' || byte == '\r' || byte == '\n';
}

spisor_status upstream_call_peek(upstream_call *call, char *character, spisor_refusal *refusal) {
    preamble before = {0, 0};
    *character = '\0';
    call->peeked.size = (uint32_t)sizeof call->peeked;
    for (;;) {
        spisor_status status = upstream_call_read(call, &call->peeked, refusal);
        if (status != SPISOR_OK) {
            return status == SPISOR_NONE ? SPISOR_OK : status;
        }
        for (size_t index = 0; index < call->peeked.length; index++) {
            if (!is_preamble(&before, (char)call->peeked.bytes[index])) {
                *character = (char)call->peeked.bytes[index];
                call->peeked_from = index;
                return SPISOR_OK;
            }
        }
        release_peeked(call);
    }
}

spisor_status upstream_call_read(upstream_call *call, runtime_http_chunk *chunk, spisor_refusal *refusal) {
    if (call->peeked.storage != NULL) {
        *chunk = call->peeked;
        chunk->bytes += call->peeked_from;
        chunk->length -= call->peeked_from;
        memset(&call->peeked, 0, sizeof call->peeked);
        return SPISOR_OK;
    }
    spisor_refusal given = SPISOR_INIT(spisor_refusal);
    spisor_status status = call->http->read(call->http->context, call->response.body, chunk, &given);
    return relayed(call->http, status, &given, refusal);
}

/** Makes room for `added` more bytes and the NUL, doubling, so a body of many chunks is copied few times. */
static int make_room(upstream_body *body, size_t *capacity, size_t added) {
    size_t needed = body->length + added + 1;
    if (needed <= *capacity) {
        return 1;
    }
    size_t grown = *capacity * 2 > needed ? *capacity * 2 : needed;
    char *bytes = spisor_memory_reallocate(body->bytes, grown);
    if (bytes == NULL) {
        return 0;
    }
    body->bytes = bytes;
    *capacity = grown;
    return 1;
}

/** Adds the chunk up to `limit`, answering what stopped the reading or 0 to go on. */
static int add_chunk(upstream_body *body, size_t *capacity, const runtime_http_chunk *chunk, size_t limit) {
    size_t room = limit - body->length;
    size_t added = chunk->length < room ? chunk->length : room;
    if (!make_room(body, capacity, added)) {
        return UPSTREAM_READ_OUT_OF_MEMORY;
    }
    memcpy(body->bytes + body->length, chunk->bytes, added);
    body->length += added;
    body->bytes[body->length] = '\0';
    return chunk->length > room ? UPSTREAM_READ_OVER_LIMIT : 0;
}

static int read_next(upstream_call *call, size_t limit, upstream_body *body, size_t *capacity,
                     spisor_refusal *refusal) {
    runtime_http_chunk chunk = SPISOR_INIT(runtime_http_chunk);
    spisor_status status = upstream_call_read(call, &chunk, refusal);
    int ended = 0;
    if (status == SPISOR_OK) {
        ended = add_chunk(body, capacity, &chunk, limit);
    } else if (status == SPISOR_NONE) {
        ended = UPSTREAM_READ_WHOLE;
    } else {
        ended = status == SPISOR_OUT_OF_MEMORY ? UPSTREAM_READ_OUT_OF_MEMORY : UPSTREAM_READ_BROKEN;
    }
    call->http->release_chunk(call->http->context, &chunk);
    return ended;
}

upstream_reading upstream_call_read_whole(upstream_call *call, size_t limit, upstream_body *body,
                                          spisor_refusal *refusal) {
    size_t capacity = FIRST_CAPACITY;
    memset(body, 0, sizeof *body);
    body->bytes = spisor_memory_allocate(capacity);
    int ended = body->bytes == NULL ? UPSTREAM_READ_OUT_OF_MEMORY : 0;
    if (ended == 0) {
        body->bytes[0] = '\0';
    }
    while (ended == 0) {
        ended = read_next(call, limit, body, &capacity, refusal);
    }
    if (ended == UPSTREAM_READ_OUT_OF_MEMORY) {
        spisor_memory_release(body->bytes);
        memset(body, 0, sizeof *body);
    }
    return (upstream_reading)ended;
}

static void release_answer(upstream_call *call) {
    runtime_http_body *body = call->response.body;
    release_peeked(call);
    call->http->release_response(call->http->context, &call->response);
    call->http->release_body(call->http->context, body);
}

void upstream_call_forget_answer(upstream_call *call) {
    release_answer(call);
    memset(&call->response, 0, sizeof call->response);
}

int upstream_call_cancelled(const upstream_call *call) {
    return call->entry != NULL && token_table_cancelled(call->calls, call->entry);
}

void upstream_call_close(upstream_call *call) {
    if (call->calls != NULL) {
        token_table_remove(call->calls, call->entry);
        release_answer(call);
        if (call->cancel != NULL) {
            call->http->release_cancel(call->http->context, call->cancel);
        }
    }
    memset(call, 0, sizeof *call);
}
