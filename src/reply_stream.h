#ifndef CUSTOM_PROVIDER_REPLY_STREAM_H
#define CUSTOM_PROVIDER_REPLY_STREAM_H

#include "forebay/provider.h"
#include "upstream_call.h"

/** The message a call or a stream ended by its token's cancellation answers with. */
#define REPLY_CANCELLED_MESSAGE "custom-provider: the request was cancelled"

/**
 * A streamed answer read through its endpoint's decoder, holding the open call until it is released, so its token
 * still ends it. `body_limit` bounds the bytes that may arrive without yielding an event.
 *
 * @param call moved into the stream when it answers OK, else left to the caller.
 * @return OK; MALFORMED or REFUSED when the format's service opens no decoder; OUT_OF_MEMORY.
 */
spisor_status reply_stream_open(upstream_call *call, wire_codec codec, size_t body_limit,
                                forebay_provider_stream **stream, spisor_refusal *refusal);

/** The contract's `next`: OK, or OUT_OF_MEMORY, after which the same event may be asked for again. */
spisor_status reply_stream_next(forebay_provider_stream *stream, forebay_provider_next_answer *answer);

/** Ends the stream upstream when it has not ended and frees it. NULL does nothing. */
void reply_stream_release(forebay_provider_stream *stream);

#endif
