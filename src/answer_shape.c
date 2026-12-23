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
    {"insufficient_quota", 429},    {"rate_limit_exceeded", 429},  {"rate_limit_error", 429},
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

static int is_refused_key(const cJSON *name) {
    static const char *const NAMES[] = {"invalid_api_key", "authentication_error", "API_KEY_INVALID"};
    for (size_t index = 0; cJSON_IsString(name) && index < sizeof NAMES / sizeof NAMES[0]; index++) {
        if (strcmp(name->valuestring, NAMES[index]) == 0) {
            return 1;
        }
    }
    return 0;
}

/** @implNote Google names it in a detail, and sends the whole answer in a list to a request for a stream. */
static int error_refuses_key(const cJSON *root) {
    const cJSON *error = member(cJSON_IsArray(root) ? cJSON_GetArrayItem(root, 0) : root, "error");
    const cJSON *detail = NULL;
    int refuses = is_refused_key(member(error, "code")) || is_refused_key(member(error, "type"));
    cJSON_ArrayForEach(detail, member(error, "details")) {
        refuses = refuses || is_refused_key(member(detail, "reason"));
    }
    return refuses;
}

int answer_names_refused_key(const char *body, int *named) {
    cJSON *root = NULL;
    const char *reason = NULL;
    *named = 0;
    if (body == NULL) {
        return 1;
    }
    if (naula_json_parse_keeping_last_value((const uint8_t *)body, strlen(body), &root, &reason) == NAULA_OUT_OF_MEMORY) {
        return 0;
    }
    *named = error_refuses_key(root);
    cJSON_Delete(root);
    return 1;
}
