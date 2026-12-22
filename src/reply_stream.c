#include "reply_stream.h"

#include <string.h>

#include "endpoint_keys.h"
#include "secret_text.h"
#include "spisor/allocation.h"
#include "text.h"

#define BROKEN_STREAM "custom-provider: the endpoint's stream broke: "

/**
 * The bytes read and not yet decoded, a long key in them hidden: the first `ready` go to the decoder next, `waiting` 1
 * while they do, and those after them may be the key's beginning, so they wait for the next chunk.
 */
typedef struct held_bytes {
    char *bytes;
    size_t length;
    size_t ready;
    int waiting;
} held_bytes;

struct forebay_provider_stream {
    upstream_call call;
    wire_codec codec;
    char *key;
    void *decoder;
    /** A chunk read and not yet added to `held`, kept while memory is out so it is added again. */
    runtime_http_chunk chunk;
    held_bytes held;
    int body_ended;
    int finished;
    wire_events events;
    size_t next_event;
    /** The error event last answered, its texts the stream's own, when the short key had to be hidden in them. */
    forebay_ir_event shown_error;
    size_t silent_bytes;
    size_t body_limit;
    char *failure;
};

spisor_status reply_stream_open(const reply_source *source, forebay_provider_stream **stream,
                                spisor_refusal *refusal) {
    forebay_provider_stream *opened = spisor_memory_allocate_zeroed(1, sizeof *opened);
    if (opened == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    spisor_status status = source->codec.format->open_decoder(source->codec.service, &opened->decoder, refusal);
    if (status != SPISOR_OK) {
        spisor_memory_release(opened);
        return status;
    }
    opened->call = *source->call;
    memset(source->call, 0, sizeof *source->call);
    token_table_answered(opened->call.calls, opened->call.entry);
    opened->key = *source->key;
    *source->key = NULL;
    opened->codec = source->codec;
    opened->chunk.size = (uint32_t)sizeof opened->chunk;
    opened->body_limit = source->body_limit;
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
    if (stream->failure == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    secret_hide(stream->failure, stream->key);
    return SPISOR_OK;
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

/** Settles the held bytes: at the body's end all of them, else those that cannot be the key's beginning. */
static void settle_held(forebay_provider_stream *stream) {
    held_bytes *held = &stream->held;
    held->ready = held->length;
    if (secret_is_long(stream->key)) {
        size_t settled = secret_hide_in_piece(held->bytes, held->length, stream->key);
        held->ready = stream->body_ended ? held->length : settled;
    }
    held->waiting = held->ready > 0 || stream->body_ended;
}

/** Adds the chunk to the held bytes and releases it; OUT_OF_MEMORY leaves both to be added again. */
static spisor_status hold_chunk(forebay_provider_stream *stream) {
    held_bytes *held = &stream->held;
    size_t added = stream->chunk.length;
    if (added > 0) {
        char *grown = spisor_memory_reallocate(held->bytes, held->length + added);
        if (grown == NULL) {
            return SPISOR_OUT_OF_MEMORY;
        }
        held->bytes = grown;
        memcpy(held->bytes + held->length, stream->chunk.bytes, added);
        held->length += added;
    }
    release_chunk(stream);
    stream->silent_bytes += added;
    settle_held(stream);
    return SPISOR_OK;
}

static void drop_decoded(held_bytes *held) {
    held->length -= held->ready;
    if (held->length > 0) {
        memmove(held->bytes, held->bytes + held->ready, held->length);
    }
    held->ready = 0;
    held->waiting = 0;
}

static spisor_status decode_held(forebay_provider_stream *stream) {
    wire_piece piece = {(const uint8_t *)stream->held.bytes, stream->held.ready, stream->body_ended};
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    spisor_status status =
        stream->codec.format->decode(stream->codec.service, stream->decoder, &piece, &stream->events, &refusal);
    if (status == SPISOR_OK) {
        stream->finished = piece.last;
        drop_decoded(&stream->held);
        stream->silent_bytes = stream->events.count > 0 ? 0 : stream->silent_bytes;
    } else if (status != SPISOR_OUT_OF_MEMORY) {
        status = break_stream(stream, refusal.detail);
    }
    spisor_refusal_release(&refusal);
    return status;
}

/** Reads the next bytes when none wait, and decodes those that are settled. */
static spisor_status take_bytes(forebay_provider_stream *stream) {
    spisor_status status = SPISOR_OK;
    if (!stream->held.waiting) {
        status = stream->chunk.storage == NULL ? read_chunk(stream) : SPISOR_OK;
        if (status == SPISOR_OK && stream->failure == NULL) {
            status = hold_chunk(stream);
        }
    }
    if (status == SPISOR_OK && stream->held.waiting) {
        status = decode_held(stream);
    }
    if (status == SPISOR_OK && stream->failure == NULL && stream->silent_bytes > stream->body_limit) {
        status = break_stream(stream, "it sent more than body_limit_bytes without one whole event");
    }
    return status;
}

/** Reads and decodes until an event is there or the stream ended or broke. */
static spisor_status fill_events(forebay_provider_stream *stream) {
    spisor_status status = SPISOR_OK;
    while (status == SPISOR_OK && stream->next_event == stream->events.count && !stream->finished &&
           stream->failure == NULL) {
        stream->codec.format->release_events(stream->codec.service, &stream->events);
        stream->next_event = 0;
        status = take_bytes(stream);
    }
    return status;
}

static void release_shown_error(forebay_provider_stream *stream) {
    spisor_memory_release((char *)stream->shown_error.error_type);
    spisor_memory_release((char *)stream->shown_error.message);
    memset(&stream->shown_error, 0, sizeof stream->shown_error);
}

/** A copy of the text with the key hidden, NULL for NULL; `*whole` is cleared out of memory. */
static const char *hidden_copy(const char *text, const char *key, int *whole) {
    char *copy = text == NULL ? NULL : spisor_memory_duplicate_text(text);
    if (copy != NULL) {
        secret_hide(copy, key);
    }
    *whole = *whole && (text == NULL || copy != NULL);
    return copy;
}

/**
 * The event as it is answered: an error's type and message as copies with the key hidden, its other members left out,
 * when the key is too short to have been hidden in the bytes, where it may be a word the format needs.
 */
static spisor_status show_event(forebay_provider_stream *stream, const forebay_ir_event **shown) {
    const forebay_ir_event *event = &stream->events.events[stream->next_event];
    int whole = 1;
    *shown = event;
    if (event->kind == FOREBAY_IR_EVENT_ERROR && !secret_is_long(stream->key)) {
        stream->shown_error.kind = event->kind;
        stream->shown_error.error_type = hidden_copy(event->error_type, stream->key, &whole);
        stream->shown_error.message = hidden_copy(event->message, stream->key, &whole);
        *shown = &stream->shown_error;
    }
    stream->next_event += whole ? 1u : 0u;
    return whole ? SPISOR_OK : SPISOR_OUT_OF_MEMORY;
}

spisor_status reply_stream_next(forebay_provider_stream *stream, forebay_provider_next_answer *answer) {
    answer->kind = 0;
    answer->event = NULL;
    answer->failure = NULL;
    release_shown_error(stream);
    spisor_status status = fill_events(stream);
    if (status != SPISOR_OK) {
        return status;
    }
    if (stream->next_event < stream->events.count) {
        status = show_event(stream, &answer->event);
        if (status != SPISOR_OK) {
            answer->event = NULL;
            return status;
        }
        answer->kind = FOREBAY_PROVIDER_NEXT_EVENT;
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
    endpoint_key_release(stream->key);
    release_shown_error(stream);
    spisor_memory_release(stream->held.bytes);
    spisor_memory_release(stream->failure);
    spisor_memory_release(stream);
}
