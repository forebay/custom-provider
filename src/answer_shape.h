#ifndef CUSTOM_CONNECTOR_ANSWER_SHAPE_H
#define CUSTOM_CONNECTOR_ANSWER_SHAPE_H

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

/** What is wrong with the account a failure came on, SPENT for one whose spend cap ends all its models alike for a while. */
typedef enum account_fault { ACCOUNT_FAULT_NONE, ACCOUNT_FAULT_KEY_REFUSED, ACCOUNT_FAULT_NO_CREDIT, ACCOUNT_FAULT_SPENT } account_fault;

/**
 * The fault of the account a failure's body names by its error's `type`, `code` or `reason`, never by its sentence; 0 out of
 * memory.
 */
int answer_names_fault(const char *body, account_fault *fault);

#endif
