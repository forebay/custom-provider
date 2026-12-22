/**
 * @file
 * An answer of 200 to 299 that is not what was asked for: a body that is not the format's answer, an error sent inside
 * one, and a stream answered with something else.
 */

#include "answers.h"

typedef struct body_case {
    const char *model;
    const char *body;
} body_case;

/** Answers a request for `model` with 200, `type` as the content type, NULL for none, and `body`. */
static void answer_with(provider_world *world, const char *model, uint32_t stream, const char *type, const char *body,
                        forebay_provider_handle_answer *answer) {
    static const char *chunks[1];
    chunks[0] = body;
    world_script(world, 200, chunks, 1);
    if (type != NULL) {
        world->http.script.header_names[0] = "content-type";
        world->http.script.header_values[0] = type;
    }
    CHECK(world_handle(world, model, stream, 1, answer) == SPISOR_OK);
}

static void a_body_that_is_not_the_format_s_answer_is_a_502(void) {
    static const char *const MODELS[] = {"open/small", "gem/flash", "ant/opus"};
    static const char *const BODIES[] = {"{}",   "[]", "\"text\"", "null", "<html>login</html>",
                                         "",     "{\"choices\":[]}", "{\"choices\":[1]}", "{\"candidates\":[]}",
                                         "{\"content\":\"text\"}", "{\"error\":null}"};
    provider_world world;
    world_open(&world);
    for (size_t index = 0; index < 3 * sizeof BODIES / sizeof BODIES[0]; index++) {
        forebay_provider_handle_answer answer;
        answer_with(&world, MODELS[index % 3], 0, NULL, BODIES[index / 3], &answer);
        expect_own_failure(&answer, 502, "FOREBAY_REPLY_PROVIDER_FAILURE", "is not in its format");
        world_release(&world, &answer);
    }
    world_close(&world);
}

static void an_answer_with_nothing_said_is_still_one(void) {
    static const body_case CASES[] = {
        {"gem/flash", "{\"promptFeedback\":{\"blockReason\":\"SAFETY\"}}"},
        {"ant/opus", "{\"id\":\"r\",\"type\":\"message\",\"role\":\"assistant\",\"model\":\"o\",\"content\":[],"
                     "\"stop_reason\":\"end_turn\"}"},
        {"open/small", "{\"id\":\"r\",\"model\":\"m\",\"error\":null,\"choices\":[{\"index\":0,\"message\":"
                       "{\"role\":\"assistant\",\"content\":\"\"},\"finish_reason\":\"stop\"}]}"},
    };
    provider_world world;
    world_open(&world);
    for (size_t index = 0; index < sizeof CASES / sizeof CASES[0]; index++) {
        expect_served(&world, CASES[index].model, CASES[index].body);
    }
    world_close(&world);
}

/** An error inside a 200, and the status it is handed on with. */
typedef struct error_case {
    const char *model;
    const char *body;
    uint32_t status;
} error_case;

static const error_case ERRORS[] = {
    {"open/small", "{\"error\":{\"code\":429,\"message\":\"slow down\"}}", 429},
    {"open/small", "{\"error\":{\"code\":\"insufficient_quota\",\"type\":\"insufficient_quota\"}}", 429},
    {"open/small", "{\"error\":{\"code\":\"invalid_api_key\",\"type\":\"invalid_request_error\"}}", 401},
    {"open/small", "{\"error\":{\"message\":\"nothing known\",\"code\":7}}", 502},
    {"open/small", "{\"error\":\"model not found\"}", 502},
    {"open/small", "{\"error\":{\"code\":503},\"choices\":[{\"message\":{\"content\":\"a\"}}]}", 503},
    {"gem/flash", "{\"error\":{\"code\":503,\"status\":\"UNAVAILABLE\"}}", 503},
    {"ant/opus", "{\"type\":\"error\",\"error\":{\"type\":\"overloaded_error\",\"message\":\"Overloaded\"}}", 529},
    {"ant/opus", "{\"type\":\"error\",\"error\":{\"type\":\"rate_limit_error\",\"message\":\"slow\"}}", 429},
};

static void an_error_inside_a_200_is_handed_on_as_the_failure_it_is(uint32_t stream) {
    for (size_t index = 0; index < sizeof ERRORS / sizeof ERRORS[0]; index++) {
        const error_case *error = &ERRORS[index];
        provider_world world;
        forebay_provider_handle_answer answer;
        world_open(&world);
        answer_with(&world, error->model, stream, "application/json; charset=utf-8", error->body, &answer);
        if (answer.kind != FOREBAY_PROVIDER_HANDLE_FAILURE || answer.failure->status != error->status ||
            strcmp(answer.failure->body, error->body) != 0) {
            check_fail(error->body, "expected a failure of %u, got kind %u of %u", error->status, answer.kind,
                       answer.failure == NULL ? 0 : answer.failure->status);
        }
        if (answer.kind == FOREBAY_PROVIDER_HANDLE_STREAM) {
            end_stream(&world, answer.stream);
        }
        world_release(&world, &answer);
        if (error->status == 429) {
            expect_cooling(&world, error->model, 7500);
        }
        world_close(&world);
    }
}

static void a_stream_answered_with_something_else_is_judged_whole(void) {
    provider_world world;
    forebay_provider_handle_answer answer;
    world_open(&world);
    answer_with(&world, "ant/opus", 1, "text/html", "<html>login</html>", &answer);
    expect_own_failure(&answer, 502, "FOREBAY_REPLY_PROVIDER_FAILURE", "is not in its format");
    world_release(&world, &answer);
    answer_with(&world, "open/small", 1, "application/json", OPENAI_WHOLE, &answer);
    CHECK(answer.kind == FOREBAY_PROVIDER_HANDLE_RESPONSE);
    world_release(&world, &answer);
    answer_with(&world, "open/small", 1, "text/event-stream; charset=utf-8", "data: [DONE]\n\n", &answer);
    CHECK(answer.kind == FOREBAY_PROVIDER_HANDLE_STREAM);
    end_stream(&world, answer.stream);
    world_release(&world, &answer);
    world_close(&world);
}

int main(void) {
    spisor_json_use_library_allocator();
    a_body_that_is_not_the_format_s_answer_is_a_502();
    an_answer_with_nothing_said_is_still_one();
    an_error_inside_a_200_is_handed_on_as_the_failure_it_is(0);
    an_error_inside_a_200_is_handed_on_as_the_failure_it_is(1);
    a_stream_answered_with_something_else_is_judged_whole();
    return check_summary("answer_test");
}
