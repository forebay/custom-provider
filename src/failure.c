#include "failure.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "answer_shape.h"
#include "cJSON.h"
#include "forebay/reply.h"
#include "named_wait.h"
#include "secret_text.h"
#include "spisor/allocation.h"
#include "text.h"

#define RATE_LIMITED_STATUS 429
#define BAD_REQUEST_STATUS 400
#define UNAUTHORIZED_STATUS 401
#define NO_CREDIT_STATUS 402
#define FORBIDDEN_STATUS 403
#define BAD_GATEWAY_STATUS 502
#define MILLISECONDS_PER_SECOND 1000.0

/** One failure and all it points at, freed whole, the name and the value of each header with it. */
typedef struct failure_block {
    forebay_ir_failure failure;
    forebay_pair *headers;
    char *body;
} failure_block;

/** The answer's headers a failure hands on beside those a wait is read from. */
static const char *const RESPONSE_HEADERS[] = {
    CONTENT_TYPE_HEADER,
    "retry-after",
    "anthropic-ratelimit-unified-status",
    "anthropic-ratelimit-unified-reset",
    "anthropic-ratelimit-unified-5h-reset",
    "x-should-retry",
    "request-id",
    "x-request-id",
};

#define RESPONSE_HEADER_COUNT (sizeof RESPONSE_HEADERS / sizeof RESPONSE_HEADERS[0])

const char **failure_header_names(size_t *count) {
    size_t wait_count = 0;
    const char *const *wait_names = named_wait_header_names(&wait_count);
    *count = RESPONSE_HEADER_COUNT + wait_count;
    const char **names = spisor_memory_allocate_zeroed(*count, sizeof *names);
    if (names != NULL) {
        memcpy(names, RESPONSE_HEADERS, sizeof RESPONSE_HEADERS);
        memcpy(names + RESPONSE_HEADER_COUNT, wait_names, wait_count * sizeof *names);
    }
    return names;
}

/** Whether the vendor says itself when to ask again, beside what its other headers tell of its limits. */
static int names_a_wait(const upstream_failure *failure) {
    for (size_t index = 0; index < failure->header_count; index++) {
        if (text_equals_ignoring_case(failure->headers[index].name, "retry-after") ||
            text_equals_ignoring_case(failure->headers[index].name, "retry-after-ms")) {
            return 1;
        }
    }
    return 0;
}

/** Whether a vendor answers the status for an account's fault and for others too, so only its error's code tells. */
static int needs_the_code(int64_t status) {
    return status == BAD_REQUEST_STATUS || status == FORBIDDEN_STATUS || status == RATE_LIMITED_STATUS;
}

/**
 * @implNote A 403 is as often a model, a region or a text the account may not have, with a key that serves others. Google
 * answers a key that is no good with a 400 (`API_KEY_INVALID`, google/api/error_reason.proto; "400 can indicate invalid API
 * keys", aistudio.google.com/docs/troubleshooting, read 2026-12-24), and OpenAI an account without credit with a 429. Some servers
 * give that code to a limit per minute too, which a wait they name tells apart.
 */
static spisor_status judge(const upstream_failure *failure, endpoint_report *verdict) {
    account_fault fault = ACCOUNT_FAULT_NONE;
    if (needs_the_code(failure->status) && !answer_names_fault(failure->body, &fault)) {
        return SPISOR_OUT_OF_MEMORY;
    }
    if (fault == ACCOUNT_FAULT_NO_CREDIT && failure->status == RATE_LIMITED_STATUS && names_a_wait(failure)) {
        fault = ACCOUNT_FAULT_NONE;
    }
    verdict->is_key_refused = fault == ACCOUNT_FAULT_KEY_REFUSED || failure->status == UNAUTHORIZED_STATUS;
    verdict->status = fault == ACCOUNT_FAULT_NO_CREDIT ? NO_CREDIT_STATUS : failure->status;
    if (verdict->is_key_refused || verdict->status == NO_CREDIT_STATUS) {
        verdict->outcome = FOREBAY_ACCOUNTS_ERROR;
    } else if (verdict->status == RATE_LIMITED_STATUS) {
        verdict->is_account_limited = fault == ACCOUNT_FAULT_SPENT;
        verdict->outcome = FOREBAY_ACCOUNTS_RATE_LIMITED;
    }
    verdict->is_model_refused = verdict->outcome == 0 && failure->status == FORBIDDEN_STATUS;
    return SPISOR_OK;
}

int64_t failure_status_told(const endpoint_report *verdict) {
    return verdict->is_key_refused ? UNAUTHORIZED_STATUS : verdict->status;
}

spisor_status failure_verdict(const wire_services *formats, const upstream_failure *failure,
                              double now, endpoint_report *verdict) {
    const wait_source source = {failure->status, failure->headers, failure->header_count, failure->body};
    memset(verdict, 0, sizeof *verdict);
    verdict->now = now;
    if (judge(failure, verdict) != SPISOR_OK) {
        return SPISOR_OUT_OF_MEMORY;
    }
    return named_wait_read(formats, &source, now, &verdict->has_reset_at, &verdict->reset_at);
}

/** A failure with room for `most_headers` headers, at least one; NULL out of memory. */
static failure_block *new_block(uint32_t status, failure_retry retry, size_t most_headers) {
    failure_block *block = spisor_memory_allocate_zeroed(1, sizeof *block);
    if (block == NULL) {
        return NULL;
    }
    block->headers = spisor_memory_allocate_zeroed(most_headers, sizeof *block->headers);
    if (block->headers == NULL) {
        spisor_memory_release(block);
        return NULL;
    }
    block->failure.size = (uint32_t)sizeof block->failure;
    block->failure.status = status;
    block->failure.headers = block->headers;
    block->failure.has_retry_after = (uint32_t)retry.known;
    block->failure.retry_after_milliseconds = retry.milliseconds;
    return block;
}

/** Adds a header, both texts copied; 0 out of memory, with what was copied left to the failure's release. */
static int add_header(failure_block *block, const char *name, const char *value) {
    char *copied_name = spisor_memory_duplicate_text(name);
    char *copied_value = spisor_memory_duplicate_text(value);
    block->headers[block->failure.header_count].name = copied_name;
    block->headers[block->failure.header_count].value = copied_value;
    block->failure.header_count++;
    if (copied_value != NULL) {
        text_make_utf8(copied_value);
    }
    return copied_name != NULL && copied_value != NULL;
}

static const char *reply_kind_name(uint32_t reply_kind) {
    switch (reply_kind) {
    case FOREBAY_REPLY_API_ERROR:
        return "FOREBAY_REPLY_API_ERROR";
    case FOREBAY_REPLY_RATE_LIMITED:
        return "FOREBAY_REPLY_RATE_LIMITED";
    case FOREBAY_REPLY_INVALID_REQUEST:
        return "FOREBAY_REPLY_INVALID_REQUEST";
    default:
        return "FOREBAY_REPLY_PROVIDER_FAILURE";
    }
}

static char *body_of(const own_failure *failure) {
    cJSON *body = cJSON_CreateObject();
    char *text = NULL;
    if (body != NULL && cJSON_AddStringToObject(body, "reply_kind", reply_kind_name(failure->reply_kind)) != NULL &&
        cJSON_AddStringToObject(body, "message", failure->message) != NULL) {
        text = cJSON_PrintUnformatted(body);
    }
    cJSON_Delete(body);
    return text;
}

/** HTTP's `retry-after` takes whole seconds, so a wait is rounded up and a reset is never announced early. */
static int add_retry_after(failure_block *block, double milliseconds) {
    double seconds = ceil(milliseconds / MILLISECONDS_PER_SECOND);
    int length = snprintf(NULL, 0, "%.0f", seconds);
    char *text = length < 0 ? NULL : spisor_memory_allocate((size_t)length + 1);
    if (text == NULL) {
        return 0;
    }
    snprintf(text, (size_t)length + 1, "%.0f", seconds);
    int added = add_header(block, "retry-after", text);
    spisor_memory_release(text);
    return added;
}

/** The failure when it is whole, else NULL with it freed. */
static forebay_ir_failure *finished(failure_block *block, int whole) {
    if (!whole) {
        failure_release(&block->failure);
        return NULL;
    }
    return &block->failure;
}

forebay_ir_failure *failure_of_own(const own_failure *failure) {
    failure_block *block = new_block(failure->status, failure->retry, 2);
    if (block == NULL) {
        return NULL;
    }
    block->body = body_of(failure);
    block->failure.body = block->body;
    return finished(block, block->body != NULL && add_header(block, "content-type", "application/json") &&
                               (!failure->retry.known || add_retry_after(block, failure->retry.milliseconds)));
}

forebay_ir_failure *failure_of_upstream(upstream_failure *failure, failure_retry retry, const char *key) {
    int in_range = failure->status >= 100 && failure->status <= 599;
    uint32_t status = in_range ? (uint32_t)failure->status : BAD_GATEWAY_STATUS;
    failure_block *block = new_block(status, retry, failure->header_count + 1);
    if (block == NULL) {
        spisor_memory_release(failure->body);
        failure->body = NULL;
        return NULL;
    }
    block->body = failure->body;
    block->failure.body = block->body;
    failure->body = NULL;
    secret_hide(block->body, key);
    text_make_utf8(block->body);
    int whole = 1;
    for (size_t index = 0; whole && index < failure->header_count; index++) {
        whole = add_header(block, failure->headers[index].name, failure->headers[index].value);
        if (whole) {
            secret_hide((char *)block->headers[index].value, key);
        }
    }
    return finished(block, whole);
}

void failure_release(const forebay_ir_failure *failure) {
    failure_block *block = (failure_block *)failure;
    if (block == NULL) {
        return;
    }
    for (size_t index = 0; index < block->failure.header_count; index++) {
        spisor_memory_release((char *)block->headers[index].name);
        spisor_memory_release((char *)block->headers[index].value);
    }
    spisor_memory_release(block->headers);
    spisor_memory_release(block->body);
    spisor_memory_release(block);
}
