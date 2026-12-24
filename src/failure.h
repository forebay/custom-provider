#ifndef CUSTOM_CONNECTOR_FAILURE_H
#define CUSTOM_CONNECTOR_FAILURE_H

#include "provider_accounts.h"
#include "forebay/ir.h"
#include "wire_format.h"

/** The wait a failure asks for, in milliseconds, when `known`. */
typedef struct failure_retry {
    int known;
    double milliseconds;
} failure_retry;

/** A failure of the connector's own. */
typedef struct own_failure {
    uint32_t status;
    /** A forebay_reply_kind. */
    uint32_t reply_kind;
    const char *message;
    failure_retry retry;
} own_failure;

/** An upstream's answer that is no success: its status, its headers and its body as read. */
typedef struct upstream_failure {
    int64_t status;
    const forebay_pair *headers;
    size_t header_count;
    /** Freed by the failure built from it. */
    char *body;
} upstream_failure;

#define CONTENT_TYPE_HEADER "content-type"

/** The headers of an answer a failure hands on, `*count` static names in a list to free; NULL out of memory. */
const char **failure_header_names(size_t *count);

/**
 * What an upstream's answer says of the account it was asked on: `outcome` ERROR for a refused key, which is a 401 or a 400 or
 * a 403 whose error names it, and for an account without credit, which is a 402 or one whose error names that; RATE_LIMITED
 * for any other 429; and 0 for the rest. The reset is read by named_wait_read alike whatever the provider's format, since one
 * that speaks a vendor's format often names its waits in another's way. OK or OUT_OF_MEMORY.
 */
spisor_status failure_verdict(const wire_services *formats, const upstream_failure *failure,
                              double now, provider_report *verdict);

/** The status the failure is handed on with: 401 for a refused key and 402 for no credit, as the contract has them. */
int64_t failure_status_told(const provider_report *verdict);

/**
 * The connector's own failure, its body `{"reply_kind": <its name in forebay/reply.h>, "message": <message>}`, which a
 * proxy writes in its client's format; NULL out of memory.
 */
forebay_ir_failure *failure_of_own(const own_failure *failure);

/**
 * The upstream's failure handed on, `key` hidden in its headers and its body, which is taken from `failure` whatever is
 * answered; NULL out of memory. A status outside 100 to 599, which a failure cannot hold, becomes 502.
 */
forebay_ir_failure *failure_of_upstream(upstream_failure *failure, failure_retry retry, const char *key);

/** Frees either kind of failure. NULL does nothing. */
void failure_release(const forebay_ir_failure *failure);

#endif
