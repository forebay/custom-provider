#include "answer_shape.h"

#include <string.h>

#include "cJSON.h"
#include "naula/json.h"

#define BAD_GATEWAY_STATUS 502
#define LEAST_ERROR_STATUS 400
#define MOST_ERROR_STATUS 599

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

/** @implNote The `code` before the `type`, since OpenAI's `invalid_api_key` is of type `invalid_request_error`. */
static int64_t status_of(const cJSON *error) {
    const cJSON *code = member(error, "code");
    if (cJSON_IsNumber(code) && code->valuedouble >= LEAST_ERROR_STATUS && code->valuedouble <= MOST_ERROR_STATUS) {
        return (int64_t)code->valuedouble;
    }
    int64_t status = status_named(code);
    if (status == 0) {
        status = status_named(member(error, "type"));
    }
    return status == 0 ? BAD_GATEWAY_STATUS : status;
}

static int is_error(const cJSON *error) {
    return cJSON_IsObject(error) || cJSON_IsString(error);
}

/** Whether the body holds what the format's answer is in; a prompt Gemini blocked has feedback and no candidate. */
static int fits(const wire_format *format, const cJSON *body) {
    if (strcmp(format->name, "anthropic") == 0) {
        return cJSON_IsArray(member(body, "content"));
    }
    if (strcmp(format->name, "gemini") == 0) {
        return cJSON_IsObject(cJSON_GetArrayItem(member(body, "candidates"), 0)) ||
               cJSON_IsObject(member(body, "promptFeedback"));
    }
    return cJSON_IsObject(cJSON_GetArrayItem(member(body, "choices"), 0));
}

answer_shape answer_shape_of(const wire_format *format, const char *body, size_t length, int64_t *status) {
    cJSON *root = NULL;
    const char *reason = NULL;
    answer_shape shape = ANSWER_IS_OTHER;
    if (naula_json_parse((const uint8_t *)body, length, &root, &reason) == NAULA_OUT_OF_MEMORY) {
        shape = ANSWER_OUT_OF_MEMORY;
    } else if (is_error(member(root, "error"))) {
        shape = ANSWER_IS_ERROR;
        *status = status_of(member(root, "error"));
    } else if (fits(format, root)) {
        shape = ANSWER_FITS;
    }
    cJSON_Delete(root);
    return shape;
}
