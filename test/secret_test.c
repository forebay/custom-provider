/**
 * @file
 * A key a provider repeats: hidden in a failure's headers and body, as it is or with JSON's escapes or cut off at the
 * body's end, and in a stream's errors, left in what a model says, and a key too short to be one.
 */

#include "connector_call.h"
#include "answers.h"

#include "secret_text.h"

#define ESCAPED_KEY "ab/cd\"ef-1234567"

/** Asks open/small with `key` set, answered `status`, the header `x-request-id` when `header` is given, and `body`. */
static void ask_with_key(connector_world *world, const char *key, int64_t status, const char *header, const char *body,
                         forebay_connector_handle_answer *answer) {
    static const char *chunks[1];
    chunks[0] = body;
    world_give_key(world, "open", key);
    world_script(world, status, chunks, 1);
    if (header != NULL) {
        world->http.script.header_names[0] = "x-request-id";
        world->http.script.header_values[0] = header;
    }
    CHECK(world_handle(world, "open/small", 0, 1, answer) == SPISOR_OK);
}

static void expect_body(const char *key, int64_t status, const char *body, const char *expected) {
    connector_world world;
    forebay_connector_handle_answer answer;
    world_open(&world);
    ask_with_key(&world, key, status, NULL, body, &answer);
    if (answer.failure == NULL || strcmp(answer.failure->body, expected) != 0) {
        check_fail(expected, "the body came out as %s", answer.failure == NULL ? "none" : answer.failure->body);
    }
    world_release(&world, &answer);
    world_close(&world);
}

static void a_key_in_a_header_is_hidden(void) {
    connector_world world;
    forebay_connector_handle_answer answer;
    world_open(&world);
    ask_with_key(&world, WORLD_KEY, 400, "for " WORLD_KEY "!", "{}", &answer);
    CHECK(answer.failure != NULL && strcmp(header_of(answer.failure, "x-request-id"), "for *****************!") == 0);
    world_release(&world, &answer);
    world_close(&world);
}

static void a_key_in_a_body_is_hidden_however_json_writes_it(void) {
    expect_body(WORLD_KEY, 400, "a " WORLD_KEY WORLD_KEY " b", "a ********************************** b");
    expect_body(ESCAPED_KEY, 400, "{\"m\":\"ab\\/cd\\\"ef-1234567\"}", "{\"m\":\"******************\"}");
    expect_body(ESCAPED_KEY, 400, "{\"m\":\"\\u0061b/cd\\u0022ef-1234567\"}", "{\"m\":\"**************************\"}");
    expect_body(ESCAPED_KEY, 400, "{\"m\":\"{\\\"k\\\":\\\"ab/cd\\\\\\\"ef-1234567\\\"}\"}",
                "{\"m\":\"{\\\"k\\\":\\\"*******************\\\"}\"}");
    expect_body(WORLD_KEY, 200, "{\"error\":\"bad key " WORLD_KEY "\"}", "{\"error\":\"bad key *****************\"}");
}

static void the_part_of_a_key_a_body_is_cut_at_is_hidden(void) {
    connector_world world;
    forebay_connector_handle_answer answer;
    world_open(&world);
    world_set(&world, "{\"body_limit_bytes\": 14}");
    ask_with_key(&world, WORLD_KEY, 400, NULL, "key: " WORLD_KEY, &answer);
    CHECK(answer.failure != NULL && strcmp(answer.failure->body, "key: *********") == 0);
    world_release(&world, &answer);
    world_close(&world);
}

static void a_short_key_is_hidden_where_it_stands_alone(void) {
    expect_body("k3y7x9z", 400, "{\"m\":\"k3y7x9z\"}", "{\"m\":\"*******\"}");
    expect_body("k3y7x9z", 400, "ak3y7x9z k3y7x9z", "ak3y7x9z *******");
    expect_body("x", 400, "x: an example", "*: an example");
}

/** What a model says is its own, a file it writes for the user among it, so a key in it stays. */
static void a_good_answer_is_left_as_it_is(void) {
    static const char *const KEYS[] = {WORLD_KEY, "ollama", "not-needed"};
    for (size_t index = 0; index < 3; index++) {
        connector_world world;
        forebay_connector_handle_answer answer;
        char body[256];
        char said[64];
        snprintf(said, sizeof said, "a comma is %s here", KEYS[index]);
        snprintf(body, sizeof body, "{\"id\":\"r\",\"choices\":[{\"message\":{\"content\":\"%s\"}}]}", said);
        world_open(&world);
        ask_with_key(&world, KEYS[index], 200, NULL, body, &answer);
        CHECK(answer.kind == FOREBAY_CONNECTOR_HANDLE_RESPONSE && strcmp(answer.response->content[0].text, said) == 0);
        world_release(&world, &answer);
        world_close(&world);
    }
}

static void expect_streamed(const char *model, const char *key, const char *const *chunks, size_t count,
                            const char *said) {
    connector_world world;
    read_reply reply;
    char id[8];
    snprintf(id, sizeof id, "%.*s", (int)strcspn(model, "/"), model);
    world_open(&world);
    world_give_key(&world, id, key);
    world_script(&world, 200, chunks, count);
    forebay_connector_stream *stream = open_stream(&world, model, 1);
    read_stream(&world, stream, &reply);
    if (strncmp(reply.text, said, strlen(said)) != 0) {
        check_fail(model, "streamed \"%s\", expected \"%s\"", reply.text, said);
    }
    end_stream(&world, stream);
    world_close(&world);
}

static void a_stream_s_errors_hide_the_key(void) {
    static const char *const MODELS[] = {"open/small", "gem/flash", "ant/opus"};
    static const char *const LONG[] = {
        "data: {\"type\":\"error\",\"error\":{\"type\":\"x\",\"message\":\"bad key " WORLD_KEY "\"}}\n\n"};
    static const char *const SHORT[] = {
        "data: {\"type\":\"error\",\"error\":{\"type\":\"x\",\"message\":\"bad key k3y7x9z\",\"param\":\"k3y7x9z\"}}\n\n"};
    for (size_t index = 0; index < 3; index++) {
        expect_streamed(MODELS[index], WORLD_KEY, LONG, 1, "bad key *****************");
        expect_streamed(MODELS[index], "k3y7x9z", SHORT, 1, "bad key *******");
    }
}

static void a_stream_s_text_is_left_as_it_is(void) {
    static const char REST[] = "3456 there\"}}]}\n\n" OPENAI_STREAM_END;
    const char *const split[] = {
        "data: {\"id\":\"r1\",\"choices\":[{\"index\":0,\"delta\":{\"content\":\"" WORLD_KEY " and secret-k",
        "ey-12",
        REST};
    expect_streamed("open/small", WORLD_KEY, split, 3, WORLD_KEY " and " WORLD_KEY " there.");
}

/** An error's further members, such as its `param`, go on unless one of them holds the key. */
static void expect_members(const char *key, const char *param, int kept) {
    connector_world world;
    char body[256];
    const char *chunks[] = {body};
    snprintf(body, sizeof body,
             "data: {\"error\":{\"type\":\"x\",\"message\":\"bad\",\"param\":[1,{\"at\":\"%s\"}]}}\n\n", param);
    world_open(&world);
    world_give_key(&world, "open", key);
    world_script(&world, 200, chunks, 1);
    forebay_connector_stream *stream = open_stream(&world, "open/small", 1);
    forebay_connector_next_answer next = SPISOR_INIT(forebay_connector_next_answer);
    CHECK(connector_next(world.definition, stream, &next) == SPISOR_OK);
    CHECK(next.kind == FOREBAY_CONNECTOR_NEXT_EVENT && next.event->kind == FOREBAY_IR_EVENT_ERROR &&
          strcmp(next.event->message, "bad") == 0);
    if (next.event != NULL && (next.event->extensions != NULL) != kept) {
        check_fail(param, "the error's further members were %s", kept ? "dropped" : "kept");
    }
    end_stream(&world, stream);
    world_close(&world);
}

static void a_stream_error_s_further_members_never_carry_the_key(void) {
    expect_members(WORLD_KEY, "messages[0]", 1);
    expect_members(WORLD_KEY, "for " WORLD_KEY, 0);
    expect_members("k3y7x9z", "k3y7x9z", 0);
    expect_members("k3y7x9z", "ak3y7x9z", 1);
}

#define HOSTILE_BYTES 65536
/** More than any body needs: each character is looked at from the starts a key's length before it, twice at most. */
#define MOST_LOOKS_EACH(key) (2 * strlen(key) + 4)

/** A body of the characters of `unit` over and over, `run` backslashes before each. */
typedef struct hostile_body {
    const char *key;
    const char *unit;
    size_t run;
} hostile_body;

static void fill(char *body, const hostile_body *hostile) {
    size_t at = 0;
    for (size_t index = 0; at < HOSTILE_BYTES; index = (index + 1) % strlen(hostile->unit)) {
        for (size_t run = 0; run < hostile->run && at < HOSTILE_BYTES; run++) {
            body[at++] = '\\';
        }
        if (at < HOSTILE_BYTES) {
            body[at++] = hostile->unit[index];
        }
    }
    body[at] = '\0';
}

static void hiding_looks_at_a_hostile_body_a_bounded_number_of_times(void) {
    static const hostile_body BODIES[] = {
        {WORLD_KEY, "\\", 0},        {WORLD_KEY, "x", 1000},     {WORLD_KEY, "secret-key-12345x", 1},
        {WORLD_KEY, "s", 60},        {WORLD_KEY, "\\u0073", 0},  {"aaaaaaaaaaaaaaab", "a", 0},
        {"aaaaaaaaaaaaaaab", "a", 9}, {"aaaaaaaaaaaaaaab", "a", 5000}, {"\\\\\\\\\\\\\\b", "\\", 0},
        {"\\a\\a\\a\\a\\b", "a", 700}, {"k3y", "k3", 3},
    };
    char *body = spisor_memory_allocate(HOSTILE_BYTES + 1);
    CHECK(body != NULL);
    for (size_t index = 0; index < sizeof BODIES / sizeof BODIES[0]; index++) {
        fill(body, &BODIES[index]);
        size_t looked = secret_hide(body, BODIES[index].key);
        if (looked > HOSTILE_BYTES * MOST_LOOKS_EACH(BODIES[index].key)) {
            check_fail(BODIES[index].unit, "with runs of %u was looked at %llu times over", (unsigned)BODIES[index].run,
                       (unsigned long long)(looked / HOSTILE_BYTES));
        }
    }
    spisor_memory_release(body);
}

static void a_key_behind_a_long_run_of_backslashes_is_hidden(void) {
    char text[2100];
    memset(text, '\\', 2000);
    snprintf(text + 2000, sizeof text - 2000, "x " WORLD_KEY);
    secret_hide(text, WORLD_KEY);
    CHECK(strcmp(text + 2000, "x *****************") == 0);
    CHECK(strspn(text, "\\") == 2000);
}

int main(void) {
    spisor_json_use_library_allocator();
    a_key_in_a_header_is_hidden();
    a_key_in_a_body_is_hidden_however_json_writes_it();
    the_part_of_a_key_a_body_is_cut_at_is_hidden();
    a_short_key_is_hidden_where_it_stands_alone();
    a_good_answer_is_left_as_it_is();
    a_stream_s_errors_hide_the_key();
    a_stream_s_text_is_left_as_it_is();
    a_stream_error_s_further_members_never_carry_the_key();
    hiding_looks_at_a_hostile_body_a_bounded_number_of_times();
    a_key_behind_a_long_run_of_backslashes_is_hidden();
    return check_summary("secret_test");
}
