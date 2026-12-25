#ifndef CUSTOM_CONNECTOR_SERVING_H
#define CUSTOM_CONNECTOR_SERVING_H

/**
 * @file
 * One request being served, and the ways it is answered. serve.c brings a request to its upstream, upstream_answer.c
 * brings the upstream's answer back, and both answer through the functions here, each OK or OUT_OF_MEMORY.
 */

#include "provider_rules.h"
#include "failure.h"
#include "connector.h"
#include "upstream_call.h"

/** What a request reads, and what it holds until its answer is given. */
typedef struct serving {
    const custom_connector *connector;
    const forebay_connector_handle_argument *argument;
    forebay_connector_handle_answer *answer;
    connector_settings settings;
    provider_resolution resolution;
    double now;
    provider_account_list accounts;
    /** The account the request is served on, one of `accounts`, NULL until one was claimed. */
    const char *account;
    /** The one it is to wait for, as its limit is all but over, NULL for none. */
    const char *awaited;
    char *key;
    /** When the claimed key was set, as its claim says. */
    double key_set_at;
    /**
     * Who answers, as wire_format has it: the provider, the account's number, the model and the address,
     * never the key.
     */
    char *origin;
    /** Set in place of an answer when the provider could not read the thinking the request gave back to it. */
    int is_thinking_refused;
    /** The mark of the thinking the first try was refused for, 0 before a second one, whose refusal is the answer. */
    uint64_t blamed;
    wire_codec codec;
    wire_body body;
    upstream_request request;
    upstream_call call;
} serving;

/** Waits for a lock until the request is cancelled. */
lock_waiter serving_waiter(const serving *request);

/** Whether a status carries a refusal to answer with, OK, NONE and OUT_OF_MEMORY being none. */
int serving_is_refusal(spisor_status status);

/** The wait from `now` until `until`, 0 when that has passed, when it is `known`. */
failure_retry serving_retry_until(int known, double until, double now);

/** THROWN with `prefix` and `why` as its message. */
spisor_status serving_throw(forebay_connector_handle_answer *answer, const char *prefix, const char *why);

/** THROWN, saying the request could not be served and why, NULL for no reason given. */
spisor_status serving_answer_thrown(serving *request, const char *why);

/** THROWN as cancelled when the call's token was cancelled, else saying why it could not be served. */
spisor_status serving_answer_unreached(serving *request, const spisor_refusal *refusal);

/** A failure of the connector's own. */
spisor_status serving_answer_failure(serving *request, const own_failure *failure);

/** A failure of the connector's own saying `before`, the provider's id and `after`, its `message` not read. */
spisor_status serving_answer_about_provider(serving *request, own_failure failure, const char *before,
                                            const char *after);

/**
 * Records how the request went on the provider's key, unless another was set since; a record that fails is logged, and
 * the answer still given.
 */
void serving_report(const serving *request, const provider_report *went);

#endif
