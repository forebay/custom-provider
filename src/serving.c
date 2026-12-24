#include "serving.h"

#include <string.h>

#include "endpoint_keys.h"
#include "reply_stream.h"
#include "spisor/allocation.h"
#include "spisor/definition.h"
#include "text.h"

static int is_cancelled(const void *data) {
    const serving *request = data;
    return upstream_call_cancelled(&request->call);
}

lock_waiter serving_waiter(const serving *request) {
    const lock_waiter waiter = {is_cancelled, request};
    return waiter;
}

int serving_is_refusal(spisor_status status) {
    return status == SPISOR_REFUSED || status == SPISOR_MALFORMED;
}

failure_retry serving_retry_until(int known, double until, double now) {
    failure_retry retry = {known, 0};
    if (known && until > now) {
        retry.milliseconds = until - now;
    }
    return retry;
}

/** The message lies past the answer's first shape, so an answer that does not reach it is thrown without one. */
spisor_status serving_throw(forebay_provider_handle_answer *answer, const char *prefix, const char *why) {
    answer->kind = FOREBAY_PROVIDER_HANDLE_THROWN;
    if (!spisor_has_shape(answer->size, SPISOR_SHAPE_THROUGH(forebay_provider_handle_answer, message))) {
        return SPISOR_OK;
    }
    answer->message = text_joined(prefix, why, NULL);
    return answer->message == NULL ? SPISOR_OUT_OF_MEMORY : SPISOR_OK;
}

spisor_status serving_answer_thrown(serving *request, const char *why) {
    return serving_throw(request->answer, "custom-provider could not serve the request: ",
                         why == NULL ? "no reason was given" : why);
}

spisor_status serving_answer_unreached(serving *request, const spisor_refusal *refusal) {
    const provider_hooks *hooks = &request->provider->hooks;
    if (!upstream_call_cancelled(&request->call)) {
        return serving_answer_thrown(request, refusal->detail);
    }
    hooks->log(hooks->log_data, PROVIDER_LOG_INFO, REPLY_CANCELLED_MESSAGE);
    return serving_throw(request->answer, "", REPLY_CANCELLED_MESSAGE);
}

spisor_status serving_answer_failure(serving *request, const own_failure *failure) {
    request->answer->kind = FOREBAY_PROVIDER_HANDLE_FAILURE;
    request->answer->failure = failure_of_own(failure);
    return request->answer->failure == NULL ? SPISOR_OUT_OF_MEMORY : SPISOR_OK;
}

spisor_status serving_answer_about_endpoint(serving *request, own_failure failure, const char *before,
                                            const char *after) {
    char *message = text_joined(before, request->resolution.endpoint->id, after, NULL);
    failure.message = message;
    spisor_status status = message == NULL ? SPISOR_OUT_OF_MEMORY : serving_answer_failure(request, &failure);
    spisor_memory_release(message);
    return status;
}

/** Whether the endpoint has another key by now, or none; one that cannot be read counts as the one asked with. */
static spisor_status is_key_replaced(const serving *request, int *replaced) {
    char *key = NULL;
    spisor_status status =
        endpoint_key_read(request->provider->hooks.secrets, request->resolution.endpoint,
                                             request->account, &key, NULL);
    *replaced = status == SPISOR_NONE || (status == SPISOR_OK && strcmp(key, request->key) != 0);
    endpoint_key_release(key);
    return status == SPISOR_OUT_OF_MEMORY ? status : SPISOR_OK;
}

/** Records it under the endpoint's lock, for a key that was not replaced when it was last read. */
static spisor_status report_locked(const serving *request, const endpoint_report *went, spisor_refusal *refusal) {
    const endpoint_accounts *accounts = &request->provider->hooks.accounts;
    const char *id = request->resolution.endpoint->id;
    const lock_waiter waiter = serving_waiter(request);
    patient_lock *lock = NULL;
    spisor_status status = endpoint_accounts_lock(accounts, id, &waiter, &lock, refusal);
    if (status == SPISOR_OK) {
        status = endpoint_accounts_report(accounts, id, request->account, went, request->key_set_at, refusal);
    }
    patient_lock_release(lock);
    return status;
}

/**
 * @implNote The key is read before the lock, since the host may ask the user for it: one replaced before that read is
 * told by the key, and one replaced after it by when it was set, which is compared under the lock.
 */
static spisor_status report_on_key(const serving *request, const endpoint_report *went, spisor_refusal *refusal) {
    int replaced = 0;
    spisor_status status = is_key_replaced(request, &replaced);
    return status == SPISOR_OK && !replaced ? report_locked(request, went, refusal) : status;
}

void serving_report(const serving *request, const endpoint_report *went) {
    if (went->outcome == 0 && !went->is_model_refused) {
        return;
    }
    const provider_hooks *hooks = &request->provider->hooks;
    const char *id = request->resolution.endpoint->id;
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    if (report_on_key(request, went, &refusal) != SPISOR_OK) {
        char *why = text_joined(" went: ", refusal.detail == NULL ? "out of memory" : refusal.detail, NULL);
        char *line =
            why == NULL ? NULL : text_line_about("custom-provider could not record how a request to ", id, why);
        spisor_memory_release(why);
        if (line != NULL) {
            hooks->log(hooks->log_data, PROVIDER_LOG_WARNING, line);
        }
        spisor_memory_release(line);
    }
    spisor_refusal_release(&refusal);
}
