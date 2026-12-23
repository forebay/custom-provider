#ifndef CUSTOM_PROVIDER_ANSWER_SHAPE_H
#define CUSTOM_PROVIDER_ANSWER_SHAPE_H

#include <stddef.h>
#include <stdint.h>

#include "wire_format.h"

/** What the whole body of a 2xx is. The formats' decoders accept any JSON, an answer or not, so it is judged first. */
typedef enum answer_shape {
    ANSWER_FITS = 1,
    /** It holds an `error`, a server's failure sent inside a success; an empty one counts only without an answer. */
    ANSWER_IS_ERROR = 2,
    /** It is no JSON, or lacks the member the format's answer is in. */
    ANSWER_IS_OTHER = 3,
    ANSWER_OUT_OF_MEMORY = 4
} answer_shape;

/**
 * Judges a body for `format`.
 *
 * @param status set for ANSWER_IS_ERROR to the status the error stands for: its `code` when that is one, else what the
 * vendors document for its `type` or `code`, else 502.
 */
answer_shape answer_shape_of(const wire_format *format, const char *body, size_t length, int64_t *status);

/** Whether a failure's body says by its `type`, `code` or `reason` that the key is no good, into `*named`; 0 out of memory. */
int answer_names_refused_key(const char *body, int *named);

#endif
