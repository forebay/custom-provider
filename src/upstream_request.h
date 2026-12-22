#ifndef CUSTOM_PROVIDER_UPSTREAM_REQUEST_H
#define CUSTOM_PROVIDER_UPSTREAM_REQUEST_H

#include "endpoint_list.h"
#include "forebay/pair.h"

/** Why a request in `format` cannot name `model`, a static text, NULL when it can or the format is NULL. */
const char *upstream_model_problem(const wire_format *format, const char *model);

/** What decides an upstream request's url and headers. Every member is borrowed until the request is built. */
typedef struct upstream_target {
    const endpoint *endpoint;
    const char *model;
    int stream;
    const char *key;
    /** The client's headers, of which only those the endpoint's format takes go on. */
    const forebay_pair *client_headers;
    size_t client_header_count;
} upstream_target;

/** A POST's url, its header lines, and the one line carrying the key, which is sent to the url's origin alone. */
typedef struct upstream_request {
    char *url;
    const char *header_lines[2];
    size_t header_line_count;
    char *beta_line;
    char *secret_line;
} upstream_request;

/** Builds the request, freed with upstream_request_release; 0 out of memory, with `request` empty. */
int upstream_request_build(const upstream_target *target, upstream_request *request);

/** Frees the request, the key's bytes overwritten first. */
void upstream_request_release(upstream_request *request);

#endif
