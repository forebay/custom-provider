/**
 * @file
 * An answer of 200 to 299 that is not what was asked for: a body that is not the format's answer, an error sent inside
 * one, and a stream answered with something else.
 */

#include "connector_call.h"
#include "answers.h"

typedef struct body_case {
    const char *model;
    const char *body;
} body_case;

/** One piece of a stream sent as a body: read as an answer it would be an empty one. */
#define LONE_CHUNK                                                                                                 \
    "{\"id\":\"r\",\"object\":\"chat.completion.chunk\",\"choices\":[{\"index\":0,\"delta\":{\"content\":\"Hi\"}}]}"

/** Answers a request for `model` with 200, `type` as the content type, NULL for none, and `body`. */
static void answer_with(connector_world *world, const char *model, uint32_t stream, const char *type, const char *body,
                        forebay_connector_handle_answer *answer) {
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
                                         LONE_CHUNK,
                                         "{\"content\":\"text\"}", "{\"error\":null}"};
    connector_world world;
    world_open(&world);
    for (size_t index = 0; index < 3 * sizeof BODIES / sizeof BODIES[0]; index++) {
        forebay_connector_handle_answer answer;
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
    connector_world world;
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
    {"open/small", "{\"error\":{\"code\":\"insufficient_quota\",\"type\":\"insufficient_quota\"}}", 402},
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
        connector_world world;
        forebay_connector_handle_answer answer;
        world_open(&world);
        answer_with(&world, error->model, stream, "application/json; charset=utf-8", error->body, &answer);
        if (answer.kind != FOREBAY_CONNECTOR_HANDLE_FAILURE || answer.failure->status != error->status ||
            strcmp(answer.failure->body, error->body) != 0) {
            check_fail(error->body, "expected a failure of %u, got kind %u of %u", error->status, answer.kind,
                       answer.failure == NULL ? 0 : answer.failure->status);
        }
        if (answer.kind == FOREBAY_CONNECTOR_HANDLE_STREAM) {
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
    connector_world world;
    forebay_connector_handle_answer answer;
    world_open(&world);
    answer_with(&world, "ant/opus", 1, "text/html", "<html>login</html>", &answer);
    expect_own_failure(&answer, 502, "FOREBAY_REPLY_PROVIDER_FAILURE", "is not in its format");
    world_release(&world, &answer);
    answer_with(&world, "open/small", 1, "application/json", OPENAI_WHOLE, &answer);
    CHECK(answer.kind == FOREBAY_CONNECTOR_HANDLE_STREAM);
    end_stream(&world, answer.stream);
    world_release(&world, &answer);
    world_close(&world);
}

/** The content type is the server's word, the first character what it sent. */
static void a_stream_is_known_by_its_first_character(void) {
    static const char *const TYPES[] = {"application/json", "text/html", "text/event-stream; charset=utf-8", NULL};
    for (size_t index = 0; index < sizeof TYPES / sizeof TYPES[0]; index++) {
        connector_world world;
        read_reply reply;
        const char *chunks[] = {"", "\r\n ", OPENAI_STREAM_START, OPENAI_STREAM_REST, OPENAI_STREAM_END};
        world_open(&world);
        world_script(&world, 200, chunks, 5);
        world.http.script.header_names[0] = TYPES[index] == NULL ? NULL : "content-type";
        world.http.script.header_values[0] = TYPES[index];
        forebay_connector_stream *stream = open_stream(&world, "open/small", 1);
        if (stream != NULL) {
            read_stream(&world, stream, &reply);
            CHECK(reply.ended == FOREBAY_CONNECTOR_NEXT_END && strcmp(reply.text, "Hi there.") == 0);
        }
        end_stream(&world, stream);
        world_close(&world);
    }
}

/** What a server sends before its answer: a byte order mark, whole or in pieces, blanks and comments. */
static const char *const PREAMBLES[][3] = {
    {"\xEF\xBB\xBF", "", ""},      {"\xEF", "\xBB", "\xBF"},        {": waiting\n\n", ": still", " waiting\r\n"},
    {"\xEF\xBB\xBF: x\n", "", ""}, {":\n:\n", "\r\n", "\t: { [ <\n"},
};

#define PREAMBLE_COUNT (sizeof PREAMBLES / sizeof PREAMBLES[0])

/** Answers a request with the preamble, then `first` right behind its last piece, then `rest`. */
static void answer_after(connector_world *world, const char *const *preamble, uint32_t stream, const char *first,
                         const char *rest, forebay_connector_handle_answer *answer) {
    static char joined[1024];
    static const char *chunks[4];
    snprintf(joined, sizeof joined, "%s%s", preamble[2], first);
    chunks[0] = preamble[0];
    chunks[1] = preamble[1];
    chunks[2] = joined;
    chunks[3] = rest;
    world_script(world, 200, chunks, 4);
    CHECK(world_handle(world, "open/small", stream, 1, answer) == SPISOR_OK);
}

static void what_comes_before_a_stream_costs_no_event(void) {
    for (size_t index = 0; index < PREAMBLE_COUNT; index++) {
        connector_world world;
        forebay_connector_handle_answer answer;
        read_reply reply;
        world_open(&world);
        answer_after(&world, PREAMBLES[index], 1, OPENAI_STREAM_START, OPENAI_STREAM_REST OPENAI_STREAM_END, &answer);
        CHECK(answer.kind == FOREBAY_CONNECTOR_HANDLE_STREAM);
        if (answer.stream != NULL) {
            read_stream(&world, answer.stream, &reply);
            if (reply.ended != FOREBAY_CONNECTOR_NEXT_END || strcmp(reply.text, "Hi there.") != 0) {
                check_fail("a stream after a preamble", "%u ended %u with %s", (unsigned)index, reply.ended, reply.text);
            }
        }
        end_stream(&world, answer.stream);
        world_release(&world, &answer);
        world_close(&world);
    }
}

static void what_comes_before_a_body_leaves_it_read(uint32_t stream) {
    const uint32_t served = stream ? FOREBAY_CONNECTOR_HANDLE_STREAM : FOREBAY_CONNECTOR_HANDLE_RESPONSE;
    for (size_t index = 0; index < PREAMBLE_COUNT; index++) {
        connector_world world;
        forebay_connector_handle_answer answer;
        world_open(&world);
        answer_after(&world, PREAMBLES[index], stream, OPENAI_WHOLE, "", &answer);
        CHECK(answer.kind == served);
        if (answer.stream != NULL) {
            end_stream(&world, answer.stream);
        }
        world_release(&world, &answer);
        answer_after(&world, PREAMBLES[index], stream, "{\"error\":{\"code\":429}}", "", &answer);
        CHECK(answer.kind == FOREBAY_CONNECTOR_HANDLE_FAILURE && answer.failure->status == 429);
        world_release(&world, &answer);
        expect_cooling(&world, "open/small", 7500);
        world_close(&world);
    }
}

/** Adds the texts of a record of notes. */
static void tell_notes(char *told, size_t capacity, const spisor_value *extensions) {
    for (size_t index = 0; extensions != NULL && index < extensions->count; index++) {
        const spisor_entry *note = &extensions->entries[index];
        if (note->value.kind == SPISOR_VALUE_TEXT) {
            snprintf(told + strlen(told), capacity - strlen(told), "{%s=%s}", note->key, note->value.text);
        } else {
            snprintf(told + strlen(told), capacity - strlen(told), "{%s}", note->key);
        }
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
    tell_notes(told, capacity, event->extensions);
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
     " 1[r][o][assistant] 2/5 4[hm] 5[s1] 7 2/3[t1][look]@1 6[{\"at\":[1,\"a\"]}]@1 7@1 2/6@2 7@2 8[tool_use]{$anthropic.stopSequenceRaw}+5 9"},
    {"ant/opus",
     "{\"id\":\"r\",\"model\":\"o\",\"content\":[],\"stop_reason\":\"stop_sequence\",\"stop_sequence\":\"END\"}",
     " 1[r][o][assistant] 8[stop_sequence]{$anthropic.stopSequenceRaw=END} 9"},
    {"gem/flash",
     "{\"responseId\":\"r2\",\"modelVersion\":\"flash-1\",\"candidates\":[{\"content\":{\"role\":\"model\",\"parts\":["
     "{\"functionCall\":{\"id\":\"c1\",\"name\":\"look\",\"args\":{}},\"thoughtSignature\":\"sig\"}]}}]}",
     " 1[r2][flash-1][assistant] 2/3[c1][look]{$gemini.partExtraRaw} 6[{}] 7 8[tool_use] 9"},
    {"ant/opus", "{\"id\":\"r\",\"model\":\"o\",\"content\":[],\"stop_reason\":\"end_turn\"}",
     " 1[r][o][assistant] 8[end_turn]{$anthropic.stopSequenceRaw} 9"},
};

/** A proxy writes a response as plain JSON, which a client that asked for a stream cannot read. */
static void a_whole_answer_to_a_request_for_a_stream_is_handed_on_as_events(void) {
    for (size_t index = 0; index < sizeof REPLAYED / sizeof REPLAYED[0]; index++) {
        connector_world world;
        forebay_connector_handle_answer answer;
        forebay_connector_next_answer next = SPISOR_INIT(forebay_connector_next_answer);
        char told[512] = "";
        world_open(&world);
        answer_with(&world, REPLAYED[index].model, 1, "application/json", REPLAYED[index].body, &answer);
        CHECK(answer.kind == FOREBAY_CONNECTOR_HANDLE_STREAM);
        while (answer.stream != NULL &&
               connector_next(world.definition, answer.stream, &next) == SPISOR_OK &&
               next.kind == FOREBAY_CONNECTOR_NEXT_EVENT) {
            tell(told, sizeof told, next.event);
            CHECK(next.event->block_kind != FOREBAY_IR_BLOCK_UNKNOWN || next.event->block->raw != NULL);
        }
        if (next.kind != FOREBAY_CONNECTOR_NEXT_END || strcmp(told, REPLAYED[index].events) != 0) {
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
    what_comes_before_a_stream_costs_no_event();
    what_comes_before_a_body_leaves_it_read(0);
    what_comes_before_a_body_leaves_it_read(1);
    a_whole_answer_to_a_request_for_a_stream_is_handed_on_as_events();
    return check_summary("answer_test");
}
