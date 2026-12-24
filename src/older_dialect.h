#ifndef CUSTOM_CONNECTOR_OLDER_DIALECT_H
#define CUSTOM_CONNECTOR_OLDER_DIALECT_H

#include "forebay/ir.h"

/** A request's extensions with the notes that have forebay-library's openai service write its older members. */
typedef struct older_dialect {
    spisor_value extensions;
    /** Freed by the caller once the request is encoded. */
    spisor_entry *entries;
} older_dialect;

/**
 * Has the request written for a server of OpenAI's format that knows only its older members: the maximum as
 * `max_tokens`, and no `stream_options`. `older` holds the request's new extensions.
 *
 * @return 0 out of memory.
 */
int older_dialect_ask(forebay_ir_request *request, older_dialect *older);

#endif
