#ifndef CUSTOM_CONNECTOR_UPSTREAM_CALL_H
#define CUSTOM_CONNECTOR_UPSTREAM_CALL_H

#include "runtime/http.h"
#include "token_table.h"
#include "upstream_request.h"
#include "wire_format.h"

/** One request sent through the host's http: its open response, and the cancel its token reaches until it is closed. */
typedef struct upstream_call {
    const runtime_http *http;
    token_table *calls;
    token_entry *entry;
    runtime_http_cancel *cancel;
    runtime_http_response response;
    /** The bytes upstream_call_peek read and no read answered yet, from `peeked_from` on. */
    runtime_http_chunk peeked;
    size_t peeked_from;
} upstream_call;

/** What a request is sent with beside its url and headers. */
typedef struct upstream_sending {
    /** NULL for a request without one. */
    const wire_body *body;
    uint32_t idle_milliseconds;
    uint32_t deadline_milliseconds;
    /** The provider's id, which a route plugin keeps its choice under. */
    const char *route_key;
} upstream_sending;

/** How reading a whole answer ended. */
typedef enum upstream_reading {
    UPSTREAM_READ_WHOLE = 1,
    UPSTREAM_READ_OVER_LIMIT = 2,
    UPSTREAM_READ_BROKEN = 3,
    UPSTREAM_READ_OUT_OF_MEMORY = 4
} upstream_reading;

/** The bytes read with a NUL after them, freed with spisor_memory_release. */
typedef struct upstream_body {
    char *bytes;
    size_t length;
} upstream_body;

/**
 * Begins a call under `token`, which a cancellation of it and the end of `calls` reach from now on, whether it was sent
 * or not. Whatever it answers, `call` is closed with upstream_call_close. OK, REFUSED or OUT_OF_MEMORY.
 */
spisor_status upstream_call_begin(upstream_call *call, const runtime_http *http, token_table *calls, uint64_t token,
                                  spisor_refusal *refusal);

/**
 * Sends the request of a call that was begun and waits for the answer's head.
 *
 * @return OK; REFUSED when it was not sent, got no answer or was cancelled; OUT_OF_MEMORY.
 */
spisor_status upstream_call_open(upstream_call *call, const upstream_request *request,
                                 const upstream_sending *sending, spisor_refusal *refusal);

/**
 * Waits for the first character of the answer that is no byte order mark, no white space and in no comment line of an
 * event stream, one that begins with a colon, and leaves it to be read. What comes before it is dropped, since it means
 * nothing at a stream's beginning, and before JSON only a server that keeps the connection awake writes it.
 *
 * @param character set to it, or to 0 when the answer ends without one.
 */
spisor_status upstream_call_peek(upstream_call *call, char *character, spisor_refusal *refusal);

/** The next bytes of the answer, released with `http`'s release_chunk; its refusal is the plugin's own. */
spisor_status upstream_call_read(upstream_call *call, runtime_http_chunk *chunk, spisor_refusal *refusal);

/** The rest of the answer up to `limit` bytes; `body` holds what was read, NULL only out of memory. */
upstream_reading upstream_call_read_whole(upstream_call *call, size_t limit, upstream_body *body,
                                          spisor_refusal *refusal);

/** Closes the answer read last, so the same call can open another request. */
void upstream_call_forget_answer(upstream_call *call);

/** Whether a cancellation of the call's token reached it. */
int upstream_call_cancelled(const upstream_call *call);

/** Ends the request when it still runs and frees what the call holds; a zeroed call does nothing. */
void upstream_call_close(upstream_call *call);

#endif
