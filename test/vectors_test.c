/**
 * @file
 * Every vector under vectors/endpoints: its function called on the endpoints its argument configures, its answer
 * compared with `result`.
 */

#include "check.h"

#include "catalog.h"
#include "effort.h"
#include "endpoint_rules.h"
#include "failure.h"
#include "fake_http.h"
#include "spisor/allocation.h"
#include "spisor/json_allocation.h"
#include "spisor/json_value.h"
#include "upstream_request.h"
#include "vector_reader.h"

#define MOST_HEADERS 8

typedef cJSON *(*vector_function)(const cJSON *argument, const endpoint_list *endpoints);

static const char *text_argument(const cJSON *argument, const char *key) {
    return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(argument, key));
}

static void add_text(cJSON *object, const char *key, const char *text) {
    cJSON_AddItemToObject(object, key, text == NULL ? cJSON_CreateNull() : cJSON_CreateString(text));
}

/** The argument's object `key` as headers into `pairs`; how many. */
static size_t header_argument(const cJSON *argument, const char *key, forebay_pair pairs[MOST_HEADERS]) {
    size_t count = 0;
    const cJSON *header;
    cJSON_ArrayForEach(header, cJSON_GetObjectItemCaseSensitive(argument, key)) {
        pairs[count].name = header->string;
        pairs[count++].value = header->valuestring;
    }
    return count;
}

static cJSON *call_validate(const cJSON *argument, const endpoint_list *endpoints) {
    (void)argument;
    cJSON *problems = cJSON_CreateArray();
    for (size_t index = 0; index < endpoints->count; index++) {
        const char *problem = endpoints->items[index].problem;
        cJSON_AddItemToArray(problems, problem == NULL ? cJSON_CreateNull() : cJSON_CreateString(problem));
    }
    return problems;
}

static cJSON *call_resolve(const cJSON *argument, const endpoint_list *endpoints) {
    endpoint_resolution resolution;
    cJSON *result = cJSON_CreateObject();
    CHECK(endpoint_resolve(endpoints, text_argument(argument, "model"), &resolution));
    if (resolution.endpoint == NULL) {
        add_text(result, "problem", resolution.problem);
    } else {
        add_text(result, "endpoint", resolution.endpoint->id);
        add_text(result, "model", resolution.model);
    }
    spisor_memory_release(resolution.problem);
    return result;
}

static void add_size(cJSON *object, const char *key, uint32_t is_known, uint64_t size) {
    CHECK(is_known || size == 0);
    if (is_known) {
        cJSON_AddNumberToObject(object, key, (double)size);
    }
}

static cJSON *call_catalog(const cJSON *argument, const endpoint_list *endpoints) {
    (void)argument;
    forebay_provider_models_answer answer = SPISOR_INIT(forebay_provider_models_answer);
    CHECK(catalog_fill(endpoints, &answer) == SPISOR_OK);
    CHECK(strcmp(answer.provider.provider, "custom-provider") == 0 && answer.provider.has_ranking == 0);
    cJSON *models = cJSON_CreateArray();
    for (size_t index = 0; index < answer.provider.model_count; index++) {
        const forebay_catalog_model *offered = &answer.provider.models[index];
        cJSON *model = cJSON_CreateObject();
        add_text(model, "id", offered->id);
        add_text(model, "name", offered->name);
        add_size(model, "context", offered->has_context, offered->context);
        add_size(model, "output", offered->has_output, offered->output);
        cJSON_AddItemToArray(models, model);
    }
    catalog_release(&answer);
    return models;
}

static cJSON *call_upstream_request(const cJSON *argument, const endpoint_list *endpoints) {
    forebay_pair headers[MOST_HEADERS];
    upstream_target target;
    upstream_request request;
    target.endpoint = &endpoints->items[0];
    target.model = text_argument(argument, "model");
    target.stream = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(argument, "stream"));
    target.key = text_argument(argument, "key");
    target.client_headers = headers;
    target.client_header_count = header_argument(argument, "clientHeaders", headers);
    CHECK(upstream_request_build(&target, &request));
    cJSON *result = cJSON_CreateObject();
    add_text(result, "url", request.url);
    cJSON *lines = cJSON_AddArrayToObject(result, "headers");
    for (size_t index = 0; index < request.header_line_count; index++) {
        cJSON_AddItemToArray(lines, cJSON_CreateString(request.header_lines[index]));
    }
    add_text(result, "secret", request.secret_line);
    upstream_request_release(&request);
    return result;
}

static const char *outcome_name(uint32_t outcome) {
    if (outcome == FOREBAY_ACCOUNTS_RATE_LIMITED) {
        return "rate-limited";
    }
    return outcome == FOREBAY_ACCOUNTS_ERROR ? "error" : NULL;
}

static cJSON *call_failure(const cJSON *argument, const endpoint_list *endpoints) {
    (void)endpoints;
    forebay_pair headers[MOST_HEADERS];
    wire_services formats = {NULL, NULL, NULL, forebay_anthropic_definition_of()};
    double now = cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(argument, "now"));
    double status = cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(argument, "status"));
    upstream_failure failure = {(int64_t)status, headers, header_argument(argument, "headers", headers), NULL};
    endpoint_report verdict;
    const cJSON *body = cJSON_GetObjectItemCaseSensitive(argument, "body");
    char *sent = cJSON_IsString(body) ? spisor_memory_duplicate_text(body->valuestring) : NULL;
    failure.body = sent;
    CHECK(failure_verdict(&formats, &failure, now, &verdict) == SPISOR_OK && verdict.now == now);
    cJSON *result = cJSON_CreateObject();
    spisor_memory_release(sent);
    add_text(result, "outcome", outcome_name(verdict.outcome));
    cJSON_AddItemToObject(result, "resetAt",
                          verdict.has_reset_at ? cJSON_CreateNumber(verdict.reset_at) : cJSON_CreateNull());
    return result;
}

/** What a model that takes the efforts of `asked` is asked with, by an endpoint of its format, `openai` for none named. */
static cJSON *asked_effort(const cJSON *asked) {
    spisor_value_tree listed = SPISOR_INIT(spisor_value_tree);
    const cJSON *efforts = cJSON_GetObjectItemCaseSensitive(asked, "efforts");
    const char *format = text_argument(asked, "format");
    forebay_ir_thinking off = {0, 0, 0};
    forebay_ir_request request = SPISOR_INIT(forebay_ir_request);
    CHECK(cJSON_IsNull(efforts) || spisor_value_of_json(efforts, &listed) == SPISOR_OK);
    const effort_list takes = effort_list_read(cJSON_IsNull(efforts) ? NULL : &listed.root);
    request.effort = text_argument(asked, "wanted");
    request.thinking = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(asked, "thinkingIsOff")) ? &off : NULL;
    int is_untold = effort_ask(&request, &takes, wire_format_named(format == NULL ? "openai" : format));
    cJSON *result = cJSON_CreateObject();
    add_text(result, "effort", request.effort);
    cJSON_AddNumberToObject(result, "isUntold", is_untold);
    spisor_value_release(&listed);
    return result;
}

static cJSON *call_effort(const cJSON *argument, const endpoint_list *endpoints) {
    (void)endpoints;
    cJSON *results = cJSON_CreateArray();
    const cJSON *asked;
    cJSON_ArrayForEach(asked, cJSON_GetObjectItemCaseSensitive(argument, "asked")) {
        cJSON_AddItemToArray(results, asked_effort(asked));
    }
    return results;
}

typedef struct named_function {
    const char *name;
    vector_function call;
} named_function;

static const named_function FUNCTIONS[] = {
    {"validate", call_validate},
    {"resolve", call_resolve},
    {"catalog", call_catalog},
    {"upstream_request", call_upstream_request},
    {"failure", call_failure},
    {"effort", call_effort},
};

static vector_function function_named(const char *name) {
    for (size_t index = 0; name != NULL && index < sizeof FUNCTIONS / sizeof FUNCTIONS[0]; index++) {
        if (strcmp(FUNCTIONS[index].name, name) == 0) {
            return FUNCTIONS[index].call;
        }
    }
    return NULL;
}

/** The argument's endpoints as the setting's value, an empty list when it names none. */
static void read_endpoints(const cJSON *argument, endpoint_list *endpoints) {
    spisor_value_tree tree = SPISOR_INIT(spisor_value_tree);
    cJSON *none = cJSON_CreateArray();
    const cJSON *setting = cJSON_GetObjectItemCaseSensitive(argument, "endpoints");
    fake_http http;
    fake_http_open(&http);
    CHECK(spisor_value_of_json(setting == NULL ? none : setting, &tree) == SPISOR_OK);
    CHECK(endpoint_list_read(&http.definition, NULL, &tree, endpoints, NULL) == SPISOR_OK);
    cJSON_Delete(none);
}

static void run_vector(const char *path) {
    cJSON *vector = spisor_vector_read(path);
    const cJSON *argument = cJSON_GetObjectItemCaseSensitive(vector, "argument");
    vector_function call = function_named(text_argument(vector, "function"));
    if (call == NULL) {
        check_fail(path, "names no function this test calls");
        cJSON_Delete(vector);
        return;
    }
    endpoint_list endpoints;
    read_endpoints(argument, &endpoints);
    cJSON *result = call(argument, &endpoints);
    if (!json_equal(result, cJSON_GetObjectItemCaseSensitive(vector, "result"))) {
        char *got = cJSON_Print(result);
        check_fail(path, "answered %s", got);
        cJSON_free(got);
    }
    cJSON_Delete(result);
    endpoint_list_release(&endpoints);
    cJSON_Delete(vector);
}

int main(void) {
    spisor_json_use_library_allocator();
    char *list = check_read_text(VECTOR_LIST);
    int count = 0;
    CHECK(list != NULL);
    for (char *line = list == NULL ? NULL : strtok(list, "\r\n"); line != NULL; line = strtok(NULL, "\r\n")) {
        run_vector(line);
        count++;
    }
    free(list);
    if (count != VECTOR_COUNT) {
        check_fail("the vector list", "expected %d vectors, ran %d", VECTOR_COUNT, count);
    }
    return check_summary("vectors_test");
}
