#ifndef CUSTOM_CONNECTOR_NAMED_WAIT_H
#define CUSTOM_CONNECTOR_NAMED_WAIT_H

#include "forebay/pair.h"
#include "wire_format.h"

/** What a failed answer says of when to ask again: its headers by name, and its body, NULL for none. */
typedef struct wait_source {
    int64_t status;
    const forebay_pair *headers;
    size_t header_count;
    const char *body;
} wait_source;

/** The headers a wait is read from beside `retry-after` and Anthropic's `unified` ones, `*count` static names. */
const char *const *named_wait_header_names(size_t *count);

/**
 * When the answer says to ask again, into `*until` as milliseconds since the epoch, after `now` and at most 31 days
 * after it; `*named` 0 when it says nothing. The first of these that names one: `retry-after` in seconds or as an HTTP
 * date and Anthropic's subscription reset, `retry-after-ms`, for a 429 Anthropic's monthly spend cap, the latest reset
 * of the limits that are used up or else the soonest of all, and OpenRouter's `x-ratelimit-reset`, and Google's
 * `RetryInfo` in the body.
 *
 * @return OK or OUT_OF_MEMORY.
 */
spisor_status named_wait_read(const wire_services *formats, const wait_source *source, double now, int *named,
                              double *until);

#endif
