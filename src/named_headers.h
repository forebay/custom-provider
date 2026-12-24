#ifndef CUSTOM_CONNECTOR_NAMED_HEADERS_H
#define CUSTOM_CONNECTOR_NAMED_HEADERS_H

/**
 * @file
 * The `headers` of a provider, which its service asks for: each a fixed value, or the application's own header under
 * another name, such as the one that tells its conversations apart.
 */

#include <stddef.h>

#include "forebay/pair.h"
#include "spisor/value.h"

#define NAMED_HEADERS_MOST 8

/** Whole `name: value` lines, freed with named_headers_release. */
typedef struct named_headers {
    char *lines[NAMED_HEADERS_MOST];
    size_t count;
} named_headers;

/** Why the setting's value names no headers a request can carry, a static text; NULL when it does or is NULL. */
const char *named_headers_problem(const spisor_value *setting);

/**
 * The lines of a setting without a problem, one that is taken from the client left out when it sent none a header can
 * carry; 0 out of memory, with `headers` empty.
 */
int named_headers_build(const spisor_value *setting, const forebay_pair *client_headers, size_t client_header_count,
                        named_headers *headers);

void named_headers_release(named_headers *headers);

#endif
