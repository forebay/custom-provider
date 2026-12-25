#include "reply_stream.h"

#include <string.h>

#include "provider_keys.h"
#include "response_events.h"
#include "secret_text.h"
#include "spisor/allocation.h"
#include "text.h"

#define BROKEN_STREAM "custom-connector: the provider's stream broke: "

struct forebay_connector_stream {
    upstream_call call;
    wire_codec codec;
    char *key;
    char *origin;
    void *decoder;
    /** The bytes read and not yet decoded, kept while memory is out so they are decoded again. */
    runtime_http_chunk chunk;
    int body_ended;
    int finished;
    wire_events events;
    size_t next_event;
    /** The error event last answered, its texts the stream's own, when the key had to be hidden in it. */
    forebay_ir_event shown_error;
    size_t silent_bytes;
    size_t body_limit;
    char *failure;
    /** The whole answer the events were made from, both empty for one that is streamed. */
    wire_response answer;
    response_events made;
};

/** Moves what the source names into the stream. */
static void take_source(forebay_connector_stream *stream, const reply_source *source) {
    stream->call = *source->call;
    memset(source->call, 0, sizeof *source->call);
    stream->key = *source->key;
    *source->key = NULL;
    stream->origin = *source->origin;
    *source->origin = NULL;
    stream->codec = source->codec;
    stream->chunk.size = (uint32_t)sizeof stream->chunk;
    stream->body_limit = source->body_limit;
}

spisor_status reply_stream_open(const reply_source *source, forebay_connector_stream **stream,
                                spisor_refusal *refusal) {
    forebay_connector_stream *opened = spisor_memory_allocate_zeroed(1, sizeof *opened);
    if (opened == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    spisor_status status = source->codec.format->open_decoder(source->codec.service, &opened->decoder, refusal);
    if (status != SPISOR_OK) {
        spisor_memory_release(opened);
        return status;
    }
    take_source(opened, source);
    *stream = opened;
    return SPISOR_OK;
}

spisor_status reply_stream_of_answer(const reply_source *source, wire_response *answer,
                                     forebay_connector_stream **stream) {
    forebay_connector_stream *opened = spisor_memory_allocate_zeroed(1, sizeof *opened);
    if (opened == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    spisor_status status = response_events_make(answer->response, &opened->made);
    if (status != SPISOR_OK) {
        spisor_memory_release(opened);
        return status;
    }
    take_source(opened, source);
    opened->answer = *answer;
    memset(answer, 0, sizeof *answer);
    opened->events.events = opened->made.events;
    opened->events.count = opened->made.count;
    opened->finished = 1;
    *stream = opened;
    return SPISOR_OK;
}

static void release_chunk(forebay_connector_stream *stream) {
    stream->call.http->release_chunk(stream->call.http->context, &stream->chunk);
}

/** Ends the stream as broken for `detail`, or as cancelled; OUT_OF_MEMORY leaves it to be broken again. */
static spisor_status break_stream(forebay_connector_stream *stream, const char *detail) {
    stream->failure = upstream_call_cancelled(&stream->call)
                          ? spisor_memory_duplicate_text(REPLY_CANCELLED_MESSAGE)
                          : text_joined(BROKEN_STREAM, detail == NULL ? "no reason was given" : detail, NULL);
    if (stream->failure == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    secret_hide(stream->failure, stream->key);
    return SPISOR_OK;
}

static spisor_status read_chunk(forebay_connector_stream *stream) {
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

static int is_silent_too_long(forebay_connector_stream *stream, size_t length) {
    stream->silent_bytes = stream->events.count > 0 ? 0 : stream->silent_bytes + length;
    return stream->silent_bytes > stream->body_limit;
}

static spisor_status decode_chunk(forebay_connector_stream *stream) {
    wire_piece piece = {stream->chunk.bytes, stream->chunk.length, stream->body_ended, stream->origin};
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
static spisor_status fill_events(forebay_connector_stream *stream) {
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

static void release_shown_error(forebay_connector_stream *stream) {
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

static int is_text_with_key(const char *text, const char *key) {
    return text != NULL && secret_is_in(text, key);
}

static int is_error_with_key(const forebay_ir_event *event, const char *key) {
    return event->kind == FOREBAY_IR_EVENT_ERROR &&
           (is_text_with_key(event->error_type, key) || is_text_with_key(event->message, key) ||
            (event->extensions != NULL && secret_is_in_value(event->extensions, key)));
}

/** The event as it is answered: an error that holds the key as its type and message alone, the key hidden in both. */
static spisor_status show_event(forebay_connector_stream *stream, const forebay_ir_event **shown) {
    const forebay_ir_event *event = &stream->events.events[stream->next_event];
    int whole = 1;
    *shown = event;
    if (is_error_with_key(event, stream->key)) {
        stream->shown_error.kind = event->kind;
        stream->shown_error.error_type = hidden_copy(event->error_type, stream->key, &whole);
        stream->shown_error.message = hidden_copy(event->message, stream->key, &whole);
        *shown = &stream->shown_error;
    }
    stream->next_event += whole ? 1u : 0u;
    return whole ? SPISOR_OK : SPISOR_OUT_OF_MEMORY;
}

spisor_status reply_stream_next(forebay_connector_stream *stream, forebay_connector_next_answer *answer) {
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
        answer->kind = FOREBAY_CONNECTOR_NEXT_EVENT;
    } else if (stream->failure != NULL) {
        answer->kind = FOREBAY_CONNECTOR_NEXT_FAILURE;
        answer->failure = stream->failure;
    } else {
        answer->kind = FOREBAY_CONNECTOR_NEXT_END;
    }
    return SPISOR_OK;
}

void reply_stream_release(forebay_connector_stream *stream) {
    if (stream == NULL) {
        return;
    }
    release_chunk(stream);
    stream->codec.format->release_events(stream->codec.service, &stream->events);
    stream->codec.format->release_decoder(stream->codec.service, stream->decoder);
    stream->codec.format->release_response(stream->codec.service, &stream->answer);
    response_events_release(&stream->made);
    upstream_call_close(&stream->call);
    provider_key_release(stream->key);
    spisor_memory_release(stream->origin);
    release_shown_error(stream);
    spisor_memory_release(stream->failure);
    spisor_memory_release(stream);
}
