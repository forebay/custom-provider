#ifndef CUSTOM_CONNECTOR_REPLY_STREAM_H
#define CUSTOM_CONNECTOR_REPLY_STREAM_H

#include "forebay/connector.h"
#include "upstream_call.h"

/** The message a call or a stream ended by its token's cancellation answers with. */
#define REPLY_CANCELLED_MESSAGE "custom-connector: the request was cancelled"

/**
 * What a stream is read from. `call`, `*key` and `*origin`, who answers as wire_format has it, are moved into the stream
 * when it opens, else left to the caller; `body_limit` bounds the bytes that may arrive without yielding an event.
 */
typedef struct reply_source {
    upstream_call *call;
    wire_codec codec;
    char **key;
    char **origin;
    size_t body_limit;
} reply_source;

/**
 * A streamed answer read through its provider's decoder, the key hidden in its errors, holding the open call until its
 * release.
 *
 * @return OK; MALFORMED or REFUSED when the format's service opens no decoder; OUT_OF_MEMORY.
 */
spisor_status reply_stream_open(const reply_source *source, forebay_connector_stream **stream,
                                spisor_refusal *refusal);

/**
 * A whole answer as the stream it was asked for, its events made from `answer`, which it takes as it does what `source`
 * names; else both are left to the caller.
 *
 * @return OK; MALFORMED or REFUSED for an answer no events hold; OUT_OF_MEMORY.
 */
spisor_status reply_stream_of_answer(const reply_source *source, wire_response *answer,
                                     forebay_connector_stream **stream);

/** The contract's `next`: OK, or OUT_OF_MEMORY, after which the same event may be asked for again. */
spisor_status reply_stream_next(forebay_connector_stream *stream, forebay_connector_next_answer *answer);

/** Ends the stream upstream when it has not ended and frees it. NULL does nothing. */
void reply_stream_release(forebay_connector_stream *stream);

#endif
