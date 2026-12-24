#include "answer_shape.h"

#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "naula/json.h"

#define BAD_GATEWAY_STATUS 502
#define LEAST_ERROR_STATUS 400
#define MOST_ERROR_STATUS 599
#define STATUS_DIGITS 3

/** An error's `type` or `code` as OpenAI and Anthropic document it, and the status it comes with. */
typedef struct named_error {
    const char *name;
    int64_t status;
} named_error;

static const named_error NAMED_ERRORS[] = {
    {"invalid_api_key", 401},       {"authentication_error", 401}, {"billing_error", 402},
    {"permission_error", 403},      {"not_found_error", 404},      {"request_too_large", 413},
    {"insufficient_quota", 402},    {"rate_limit_exceeded", 429},  {"rate_limit_error", 429},
    {"slow_down", 429},             {"invalid_prompt", 400},       {"context_length_exceeded", 400},
    {"credit_balance_exhausted", 402},          {"organization_spend_limit_exceeded", 429},
    {"project_spend_limit_exceeded", 429},      {"api_key_spend_limit_exceeded", 429},
    {"organization_usage_limit_exceeded", 429}, {"server_is_overloaded", 503},
    {"invalid_request_error", 400}, {"api_error", 500},            {"server_error", 500},
    {"timeout_error", 504},         {"overloaded_error", 529},     {"service_unavailable_error", 503},
};

static const cJSON *member(const cJSON *object, const char *key) {
    return cJSON_GetObjectItemCaseSensitive(object, key);
}

/** The status of the name, 0 for none known. */
static int64_t status_named(const cJSON *name) {
    for (size_t index = 0; cJSON_IsString(name) && index < sizeof NAMED_ERRORS / sizeof NAMED_ERRORS[0]; index++) {
        if (strcmp(name->valuestring, NAMED_ERRORS[index].name) == 0) {
            return NAMED_ERRORS[index].status;
        }
    }
    return 0;
}

/** The status a code is, as a number or as its digits, 0 for none. */
static int64_t status_in(const cJSON *code) {
    double status = cJSON_IsNumber(code) ? code->valuedouble : 0;
    if (cJSON_IsString(code) && strspn(code->valuestring, "0123456789") == STATUS_DIGITS &&
        code->valuestring[STATUS_DIGITS] == '\0') {
        status = atoi(code->valuestring);
    }
    return status >= LEAST_ERROR_STATUS && status <= MOST_ERROR_STATUS ? (int64_t)status : 0;
}

/** @implNote The `code` before the `type`, since OpenAI's `invalid_api_key` is of type `invalid_request_error`. */
static int64_t status_of(const cJSON *error) {
    const cJSON *code = member(error, "code");
    int64_t status = status_in(code);
    if (status == 0) {
        status = status_named(code);
    }
    if (status == 0) {
        status = status_named(member(error, "type"));
    }
    return status == 0 ? BAD_GATEWAY_STATUS : status;
}

static int is_empty(const cJSON *json) {
    return cJSON_IsNull(json) || (cJSON_IsString(json) && json->valuestring[0] == '\0');
}

/** Whether the error says anything: a server may send one that is empty beside a whole answer. */
static int says_something(const cJSON *error) {
    const cJSON *said = NULL;
    cJSON_ArrayForEach(said, error) {
        if (!is_empty(said)) {
            return 1;
        }
    }
    return cJSON_IsString(error) && !is_empty(error);
}

static int is_error(const cJSON *error) {
    return cJSON_IsObject(error) || cJSON_IsString(error);
}

/**
 * Whether the body holds what the format's answer is in; a prompt Gemini blocked has feedback and no candidate, and an
 * OpenAI choice without a message is a piece of a stream.
 */
static int fits(const wire_format *format, const cJSON *body) {
    if (strcmp(format->name, "anthropic") == 0) {
        return cJSON_IsArray(member(body, "content"));
    }
    if (strcmp(format->name, "gemini") == 0) {
        return cJSON_IsObject(cJSON_GetArrayItem(member(body, "candidates"), 0)) ||
               cJSON_IsObject(member(body, "promptFeedback"));
    }
    if (strcmp(format->name, "openai-responses") == 0) {
        return cJSON_IsArray(member(body, "output"));
    }
    return cJSON_IsObject(member(cJSON_GetArrayItem(member(body, "choices"), 0), "message"));
}

static answer_shape shape_of(const wire_format *format, const cJSON *body) {
    const cJSON *error = member(body, "error");
    int is_answer = fits(format, body);
    if (is_error(error) && (says_something(error) || !is_answer)) {
        return ANSWER_IS_ERROR;
    }
    return is_answer ? ANSWER_FITS : ANSWER_IS_OTHER;
}

/** @implNote A key written twice keeps its last value, as the formats' decoders read it. */
answer_shape answer_shape_of(const wire_format *format, const char *body, size_t length, int64_t *status) {
    cJSON *root = NULL;
    const char *reason = NULL;
    if (naula_json_parse_keeping_last_value((const uint8_t *)body, length, &root, &reason) == NAULA_OUT_OF_MEMORY) {
        return ANSWER_OUT_OF_MEMORY;
    }
    answer_shape shape = shape_of(format, root);
    if (shape == ANSWER_IS_ERROR) {
        *status = status_of(member(root, "error"));
    }
    cJSON_Delete(root);
    return shape;
}

static int is_one_of(const cJSON *name, const char *const *names) {
    for (; cJSON_IsString(name) && *names != NULL; names++) {
        if (strcmp(name->valuestring, *names) == 0) {
            return 1;
        }
    }
    return 0;
}

/** The fault a `code`, `type` or `reason` names. */
static account_fault fault_named(const cJSON *name) {
    static const char *const REFUSED_KEY[] = {"invalid_api_key", "authentication_error", "API_KEY_INVALID", NULL};
    static const char *const NO_CREDIT[] = {"insufficient_quota", "billing_error", "credit_balance_exhausted", NULL};
    static const char *const SPENT[] = {"enforced_spend_limit_reached",      "organization_spend_limit_exceeded",
                                        "project_spend_limit_exceeded",      "api_key_spend_limit_exceeded",
                                        "organization_usage_limit_exceeded", NULL};
    if (is_one_of(name, REFUSED_KEY)) {
        return ACCOUNT_FAULT_KEY_REFUSED;
    }
    if (is_one_of(name, NO_CREDIT)) {
        return ACCOUNT_FAULT_NO_CREDIT;
    }
    return is_one_of(name, SPENT) ? ACCOUNT_FAULT_SPENT : ACCOUNT_FAULT_NONE;
}

/**
 * The fault an error names, the narrowest name first.
 *
 * @implNote OpenAI's `type` can still be `insufficient_quota` beside the `code` of a spend limit. Google names the fault in
 * a detail, and sends the whole answer in a list to a request for a stream.
 */
static account_fault fault_of(const cJSON *root) {
    const cJSON *error = member(cJSON_IsArray(root) ? cJSON_GetArrayItem(root, 0) : root, "error");
    const cJSON *detail = NULL;
    account_fault fault = fault_named(member(member(error, "details"), "error_code"));
    if (fault == ACCOUNT_FAULT_NONE) {
        fault = fault_named(member(error, "code"));
    }
    cJSON_ArrayForEach(detail, member(error, "details")) {
        fault = fault == ACCOUNT_FAULT_NONE ? fault_named(member(detail, "reason")) : fault;
    }
    return fault == ACCOUNT_FAULT_NONE ? fault_named(member(error, "type")) : fault;
}

int answer_names_fault(const char *body, account_fault *fault) {
    cJSON *root = NULL;
    const char *reason = NULL;
    *fault = ACCOUNT_FAULT_NONE;
    if (body == NULL) {
        return 1;
    }
    if (naula_json_parse_keeping_last_value((const uint8_t *)body, strlen(body), &root, &reason) == NAULA_OUT_OF_MEMORY) {
        return 0;
    }
    *fault = fault_of(root);
    cJSON_Delete(root);
    return 1;
}
