#ifndef CUSTOM_CONNECTOR_UPSTREAM_REQUEST_H
#define CUSTOM_CONNECTOR_UPSTREAM_REQUEST_H

#include "provider_list.h"
#include "forebay/pair.h"
#include "named_headers.h"

/** Those of the provider, and the two of the anthropic format. */
#define UPSTREAM_HEADERS_MOST (NAMED_HEADERS_MOST + 2)

/** Why a request in `format` cannot name `model`, a static text, NULL when it can or the format is NULL. */
const char *upstream_model_problem(const wire_format *format, const char *model);

/** The client's header a request to the provider goes on with by its format, in lower case, NULL for none. */
const char *upstream_client_header(const provider *asked);

/** What decides an upstream request's url and headers. Every member is borrowed until the request is built. */
typedef struct upstream_target {
    const provider *provider;
    const char *model;
    int stream;
    const char *key;
    /** The client's headers, of which only those the provider's format takes and those its `headers` name go on. */
    const forebay_pair *client_headers;
    size_t client_header_count;
} upstream_target;

/** A request's url, its header lines, and the one line carrying the key, which is sent to the url's origin alone. */
typedef struct upstream_request {
    /** Static text. */
    const char *method;
    char *url;
    const char *header_lines[UPSTREAM_HEADERS_MOST];
    size_t header_line_count;
    char *beta_line;
    named_headers named;
    char *secret_line;
} upstream_request;

/** Builds the request, freed with upstream_request_release; 0 out of memory, with `request` empty. */
int upstream_request_build(const upstream_target *target, upstream_request *request);

/**
 * Builds the question for what `url` lists, sent with the provider's headers and its key, as `key_as` says, "bearer",
 * "x-api-key" or "x-goog-api-key", or for NULL as its format does; 0 out of memory, with `request` empty.
 */
int upstream_question_build(const provider *asked, const char *key, const char *key_as, const char *url,
                            upstream_request *request);

/** Frees the request, the key's bytes overwritten first. */
void upstream_request_release(upstream_request *request);

#endif
