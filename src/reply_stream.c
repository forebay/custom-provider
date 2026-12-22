#include "reply_stream.h"

#include <string.h>

#include "spisor/allocation.h"
#include "text.h"

#define BROKEN_STREAM "custom-provider: the endpoint's stream broke: "

struct forebay_provider_stream {
    upstream_call call;
    wire_codec codec;
    void *decoder;
    /** The bytes read and not yet decoded, kept while memory is out so they are decoded again. */
    runtime_http_chunk chunk;
    int body_ended;
    int finished;
    wire_events events;
    size_t next_event;
    size_t silent_bytes;
    size_t body_limit;
    char *failure;
};

spisor_status reply_stream_open(upstream_call *call, wire_codec codec, size_t body_limit,
                                forebay_provider_stream **stream, spisor_refusal *refusal) {
    forebay_provider_stream *opened = spisor_memory_allocate_zeroed(1, sizeof *opened);
    if (opened == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    spisor_status status = codec.format->open_decoder(codec.service, &opened->decoder, refusal);
    if (status != SPISOR_OK) {
        spisor_memory_release(opened);
        return status;
    }
    opened->call = *call;
    memset(call, 0, sizeof *call);
    opened->codec = codec;
    opened->chunk.size = (uint32_t)sizeof opened->chunk;
    opened->body_limit = body_limit;
    *stream = opened;
    return SPISOR_OK;
}

static void release_chunk(forebay_provider_stream *stream) {
    stream->call.http->release_chunk(stream->call.http->context, &stream->chunk);
}

/** Ends the stream as broken for `detail`, or as cancelled; OUT_OF_MEMORY leaves it to be broken again. */
static spisor_status break_stream(forebay_provider_stream *stream, const char *detail) {
    stream->failure = upstream_call_cancelled(&stream->call)
                          ? spisor_memory_duplicate_text(REPLY_CANCELLED_MESSAGE)
                          : text_joined(BROKEN_STREAM, detail == NULL ? "no reason was given" : detail, NULL);
    return stream->failure == NULL ? SPISOR_OUT_OF_MEMORY : SPISOR_OK;
}

static spisor_status read_chunk(forebay_provider_stream *stream) {
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    spisor_status status = upstream_call_read(&stream->call, &stream->chunk, &refusal);
    if (status == SPISOR_NONE) {
        stream->body_ended = 1;
        status = SPISOR_OK;
    } else if (status == SPISOR_REFUSED || status == SPISOR_MALFORMED) {
        status = break_stream(stream, refusal.detail);
    }
    spisor_refusal_release(&refusal);
    return status;
}

static int is_silent_too_long(forebay_provider_stream *stream, size_t length) {
    stream->silent_bytes = stream->events.count > 0 ? 0 : stream->silent_bytes + length;
    return stream->silent_bytes > stream->body_limit;
}

static spisor_status decode_chunk(forebay_provider_stream *stream) {
    wire_piece piece = {stream->chunk.bytes, stream->chunk.length, stream->body_ended};
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    spisor_status status =
        stream->codec.format->decode(stream->codec.service, stream->decoder, &piece, &stream->events, &refusal);
    if (status == SPISOR_OK) {
        stream->finished = piece.last;
        release_chunk(stream);
        if (is_silent_too_long(stream, piece.length)) {
            status = break_stream(stream, "it sent more than body_limit_bytes without one whole event");
        }
    } else if (status != SPISOR_OUT_OF_MEMORY) {
        status = break_stream(stream, refusal.detail);
    }
    spisor_refusal_release(&refusal);
    return status;
}

/** Reads and decodes until an event is there or the stream ended or broke. */
static spisor_status fill_events(forebay_provider_stream *stream) {
    spisor_status status = SPISOR_OK;
    while (status == SPISOR_OK && stream->next_event == stream->events.count && !stream->finished &&
           stream->failure == NULL) {
        stream->codec.format->release_events(stream->codec.service, &stream->events);
        stream->next_event = 0;
        if (stream->chunk.storage == NULL && !stream->body_ended) {
            status = read_chunk(stream);
        }
        if (status == SPISOR_OK && stream->failure == NULL) {
            status = decode_chunk(stream);
        }
    }
    return status;
}

spisor_status reply_stream_next(forebay_provider_stream *stream, forebay_provider_next_answer *answer) {
    answer->kind = 0;
    answer->event = NULL;
    answer->failure = NULL;
    spisor_status status = fill_events(stream);
    if (status != SPISOR_OK) {
        return status;
    }
    if (stream->next_event < stream->events.count) {
        answer->kind = FOREBAY_PROVIDER_NEXT_EVENT;
        answer->event = &stream->events.events[stream->next_event++];
    } else if (stream->failure != NULL) {
        answer->kind = FOREBAY_PROVIDER_NEXT_FAILURE;
        answer->failure = stream->failure;
    } else {
        answer->kind = FOREBAY_PROVIDER_NEXT_END;
    }
    return SPISOR_OK;
}

void reply_stream_release(forebay_provider_stream *stream) {
    if (stream == NULL) {
        return;
    }
    release_chunk(stream);
    stream->codec.format->release_events(stream->codec.service, &stream->events);
    stream->codec.format->release_decoder(stream->codec.service, stream->decoder);
    upstream_call_close(&stream->call);
    spisor_memory_release(stream->failure);
    spisor_memory_release(stream);
}
