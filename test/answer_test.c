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

static void an_answer_that_is_whole_is_served_whatever_stands_beside_it(void) {
    static const body_case CASES[] = {
        {"gem/flash", "{\"promptFeedback\":{\"blockReason\":\"SAFETY\"}}"},
        {"ant/opus", "{\"id\":\"r\",\"type\":\"message\",\"role\":\"assistant\",\"model\":\"o\",\"content\":[],"
                     "\"stop_reason\":\"end_turn\"}"},
        {"open/small", "{\"id\":\"r\",\"model\":\"m\",\"error\":null,\"choices\":[{\"index\":0,\"message\":"
                       "{\"role\":\"assistant\",\"content\":\"\"},\"finish_reason\":\"stop\"}]}"},
        {"open/small", "{\"error\":\"\",\"choices\":[{\"message\":{\"content\":\"a\"}}]}"},
        {"open/small", "{\"error\":{},\"choices\":[{\"message\":{\"content\":\"a\"}}]}"},
        {"open/small", "{\"error\":{\"message\":null,\"code\":\"\"},\"choices\":[{\"message\":{\"content\":\"a\"}}]}"},
        {"open/small", "{\"choices\":[],\"model\":\"m\",\"choices\":[{\"message\":{\"content\":\"a\"}}]}"},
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
    {"open/small", "{\"error\":{}}", 502},
    {"open/small", "{\"error\":{\"code\":\"429\",\"message\":\"slow down\"}}", 429},
    {"open/small", "{\"error\":{\"code\":\"4290\"}}", 502},
    {"open/small", "{\"error\":{\"code\":\"429 too many\"}}", 502},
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
    CHECK(answer.kind == FOREBAY_PROVIDER_HANDLE_STREAM);
    end_stream(&world, answer.stream);
    world_release(&world, &answer);
    world_close(&world);
}

/** The content type is the server's word, the first character what it sent. */
static void a_stream_is_known_by_its_first_character(void) {
    static const char *const TYPES[] = {"application/json", "text/html", "text/event-stream; charset=utf-8", NULL};
    for (size_t index = 0; index < sizeof TYPES / sizeof TYPES[0]; index++) {
        provider_world world;
        read_reply reply;
        const char *chunks[] = {"", "\r\n ", OPENAI_STREAM_START, OPENAI_STREAM_REST, OPENAI_STREAM_END};
        world_open(&world);
        world_script(&world, 200, chunks, 5);
        world.http.script.header_names[0] = TYPES[index] == NULL ? NULL : "content-type";
        world.http.script.header_values[0] = TYPES[index];
        forebay_provider_stream *stream = open_stream(&world, "open/small", 1);
        if (stream != NULL) {
            read_stream(&world, stream, &reply);
            CHECK(reply.ended == FOREBAY_PROVIDER_NEXT_END && strcmp(reply.text, "Hi there.") == 0);
        }
        end_stream(&world, stream);
        world_close(&world);
    }
}

/** Adds the event as its kind and what it carries. */
static void tell(char *told, size_t capacity, const forebay_ir_event *event) {
    const char *texts[] = {event->id, event->model, event->role, event->tool_use_id, event->tool_name, event->text,
                           event->signature, event->partial_json, event->stop_reason};
    snprintf(told + strlen(told), capacity - strlen(told), " %u", event->kind);
    if (event->kind == FOREBAY_IR_EVENT_CONTENT_BLOCK_START) {
        snprintf(told + strlen(told), capacity - strlen(told), "/%u", event->block_kind);
    }
    for (size_t index = 0; index < sizeof texts / sizeof texts[0]; index++) {
        if (texts[index] != NULL) {
            snprintf(told + strlen(told), capacity - strlen(told), "[%s]", texts[index]);
        }
    }
    if (event->index > 0) {
        snprintf(told + strlen(told), capacity - strlen(told), "@%u", (unsigned)event->index);
    }
    if (event->usage != NULL) {
        snprintf(told + strlen(told), capacity - strlen(told), "+%u", (unsigned)event->usage->output_tokens);
    }
}

/** A whole answer to a request for a stream, and the events it is handed on as. */
typedef struct replayed_case {
    const char *model;
    const char *body;
    const char *events;
} replayed_case;

static const replayed_case REPLAYED[] = {
    {"open/small", OPENAI_WHOLE, " 1[r1][small-1][assistant] 2/1 3[Hi there] 7 8[end_turn]+2 9"},
    {"gem/flash", GEMINI_WHOLE, " 1[r2][flash-1][assistant] 2/1 3[Hi there] 7 8[end_turn] 9"},
    {"ant/opus",
     "{\"id\":\"r\",\"type\":\"message\",\"role\":\"assistant\",\"model\":\"o\",\"content\":["
     "{\"type\":\"thinking\",\"thinking\":\"hm\",\"signature\":\"s1\"},"
     "{\"type\":\"tool_use\",\"id\":\"t1\",\"name\":\"look\",\"input\":{\"at\":[1,\"a\"]}},"
     "{\"type\":\"web_search_tool_result\",\"x\":1}],\"stop_reason\":\"tool_use\","
     "\"usage\":{\"input_tokens\":3,\"output_tokens\":5}}",
     " 1[r][o][assistant] 2/5 4[hm] 5[s1] 7 2/3[t1][look]@1 6[{\"at\":[1,\"a\"]}]@1 7@1 2/6@2 7@2 8[tool_use]+5 9"},
    {"ant/opus", "{\"id\":\"r\",\"model\":\"o\",\"content\":[],\"stop_reason\":\"end_turn\"}",
     " 1[r][o][assistant] 8[end_turn] 9"},
};

/** A proxy writes a response as plain JSON, which a client that asked for a stream cannot read. */
static void a_whole_answer_to_a_request_for_a_stream_is_handed_on_as_events(void) {
    for (size_t index = 0; index < sizeof REPLAYED / sizeof REPLAYED[0]; index++) {
        provider_world world;
        forebay_provider_handle_answer answer;
        forebay_provider_next_answer next = SPISOR_INIT(forebay_provider_next_answer);
        char told[512] = "";
        world_open(&world);
        answer_with(&world, REPLAYED[index].model, 1, "application/json", REPLAYED[index].body, &answer);
        CHECK(answer.kind == FOREBAY_PROVIDER_HANDLE_STREAM);
        while (answer.stream != NULL &&
               world.definition->next(world.definition->context, answer.stream, &next) == SPISOR_OK &&
               next.kind == FOREBAY_PROVIDER_NEXT_EVENT) {
            tell(told, sizeof told, next.event);
            CHECK(next.event->block_kind != FOREBAY_IR_BLOCK_UNKNOWN || next.event->block->raw != NULL);
        }
        if (next.kind != FOREBAY_PROVIDER_NEXT_END || strcmp(told, REPLAYED[index].events) != 0) {
            check_fail(REPLAYED[index].events, "was handed on as%s, ended %u", told, next.kind);
        }
        end_stream(&world, answer.stream);
        world_release(&world, &answer);
        world_close(&world);
    }
}

int main(void) {
    spisor_json_use_library_allocator();
    a_body_that_is_not_the_format_s_answer_is_a_502();
    an_answer_that_is_whole_is_served_whatever_stands_beside_it();
    an_error_inside_a_200_is_handed_on_as_the_failure_it_is(0);
    an_error_inside_a_200_is_handed_on_as_the_failure_it_is(1);
    a_stream_answered_with_something_else_is_judged_whole();
    a_stream_is_known_by_its_first_character();
    a_whole_answer_to_a_request_for_a_stream_is_handed_on_as_events();
    return check_summary("answer_test");
}
