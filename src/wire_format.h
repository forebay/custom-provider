#ifndef CUSTOM_CONNECTOR_WIRE_FORMAT_H
#define CUSTOM_CONNECTOR_WIRE_FORMAT_H

/**
 * @file
 * forebay-library's `openai`, `responses`, `gemini` and `anthropic` services behind one shape, so a request path reads
 * the same whatever format its provider speaks. Every refusal filled here is the plugin's own, freed with
 * spisor_refusal_release; every answer is the service's until the release for its kind.
 */

#include <stddef.h>

#include "forebay/anthropic.h"
#include "forebay/gemini.h"
#include "forebay/openai.h"
#include "forebay/responses.h"

/** The services the formats are read and written by; no file but wire_format.c and failure.c looks inside. */
typedef struct wire_services {
    const forebay_openai_definition *openai;
    const forebay_responses_definition *responses;
    const forebay_gemini_definition *gemini;
    const forebay_anthropic_definition *anthropic;
} wire_services;

typedef struct wire_body {
    const uint8_t *bytes;
    size_t length;
    /** What the request held and the format has no place for, NULL for nothing. */
    const char *left_out;
    /** The mark of the last sealed thinking of an earlier answer it gives back, which the provider may refuse; 0 for none. */
    uint64_t last_sealed;
    union {
        forebay_openai_body_answer openai;
        forebay_responses_body_answer responses;
        forebay_gemini_body_answer gemini;
        forebay_anthropic_body_answer anthropic;
    } answer;
} wire_body;

typedef struct wire_response {
    const forebay_ir_response *response;
    union {
        forebay_openai_response_answer openai;
        forebay_responses_response_answer responses;
        forebay_gemini_response_answer gemini;
        forebay_anthropic_response_answer anthropic;
    } answer;
} wire_response;

typedef struct wire_events {
    const forebay_ir_event *events;
    size_t count;
    union {
        forebay_openai_events_answer openai;
        forebay_responses_events_answer responses;
        forebay_gemini_events_answer gemini;
        forebay_anthropic_events_answer anthropic;
    } answer;
} wire_events;

/** Who is asked and what is known of the model, for a format whose thinking only the one who wrote it can read. */
typedef struct wire_asking {
    const char *origin;
    /** The marks of sealed thinking that was refused, which stays out with all before it. */
    const uint64_t *refused;
    size_t refused_count;
    /** 1 for a model that takes `temperature` and `top_p` though it may think. */
    int takes_sampling;
} wire_asking;

/** A piece of a stream, `last` 1 for the one that ends it, and the origin it came from. */
typedef struct wire_piece {
    const uint8_t *bytes;
    size_t length;
    int last;
    const char *origin;
} wire_piece;

/**
 * One format's name, as a provider's `format` spells it, the id of its service, and operations; `service` is the
 * definition they belong to. An `origin` is who answers, which a format whose thinking only the one who wrote it can read
 * keeps beside it, and gives it back to no other; NULL keeps none. A release of a zeroed answer does
 * nothing.
 */
typedef struct wire_format {
    const char *name;
    const char *service_id;
    spisor_status (*encode_request)(const void *service, const forebay_ir_request *request, const wire_asking *asking,
                                    wire_body *body, spisor_refusal *refusal);
    void (*release_body)(const void *service, wire_body *body);
    spisor_status (*decode_response)(const void *service, const wire_piece *body, wire_response *response,
                                     spisor_refusal *refusal);
    void (*release_response)(const void *service, wire_response *response);
    spisor_status (*open_decoder)(const void *service, void **decoder, spisor_refusal *refusal);
    /** A piece answered anything but OK leaves the decoder as it was, so the same piece may be decoded again. */
    spisor_status (*decode)(const void *service, void *decoder, const wire_piece *piece, wire_events *events,
                            spisor_refusal *refusal);
    void (*release_events)(const void *service, wire_events *events);
    void (*release_decoder)(const void *service, void *decoder);
} wire_format;

typedef struct wire_codec {
    const wire_format *format;
    const void *service;
} wire_codec;

/** The format of that name, NULL for NULL and any other name. */
const wire_format *wire_format_named(const char *name);

/** Every format's name, as a refusal lists them. */
const char *wire_format_names(void);

/** A service by its id, NULL when the host offers none. */
typedef const void *(*wire_service_lookup)(void *data, const char *id);

/** Finds every format's service; the id of the first the host offers none for, NULL when all were found. */
const char *wire_services_find(wire_services *services, wire_service_lookup lookup, void *data);

/** The format with the service it belongs to. */
wire_codec wire_codec_of(const wire_services *services, const wire_format *format);

#endif
