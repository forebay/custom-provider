/**
 * @file
 * A key an endpoint repeats: in a header, in a body as it is or with JSON's escapes, cut off at a body's end, in a
 * stream's text and errors and across its pieces, and what of a key too short to be one.
 */

#include "answers.h"

#define ESCAPED_KEY "ab/cd\"ef-1234567"

/** Asks open/small with `key` set, answered `status`, the header `x-request-id` when `header` is given, and `body`. */
static void ask_with_key(provider_world *world, const char *key, int64_t status, const char *header, const char *body,
                         forebay_provider_handle_answer *answer) {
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
    provider_world world;
    forebay_provider_handle_answer answer;
    world_open(&world);
    ask_with_key(&world, key, status, NULL, body, &answer);
    if (answer.failure == NULL || strcmp(answer.failure->body, expected) != 0) {
        check_fail(expected, "the body came out as %s", answer.failure == NULL ? "none" : answer.failure->body);
    }
    world_release(&world, &answer);
    world_close(&world);
}

static void a_key_in_a_header_is_hidden(void) {
    provider_world world;
    forebay_provider_handle_answer answer;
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
    provider_world world;
    forebay_provider_handle_answer answer;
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

static void a_whole_answer_loses_a_long_key_and_keeps_a_short_one(void) {
    static const char *const KEYS[] = {WORLD_KEY, "ollama"};
    static const char *const SAID[] = {"say *****************", "say ollama"};
    for (size_t index = 0; index < 2; index++) {
        provider_world world;
        forebay_provider_handle_answer answer;
        char body[256];
        snprintf(body, sizeof body, "{\"id\":\"r\",\"model\":\"m\",\"choices\":[{\"message\":{\"content\":\"say %s\"}}]}",
                 KEYS[index]);
        world_open(&world);
        ask_with_key(&world, KEYS[index], 200, NULL, body, &answer);
        CHECK(answer.kind == FOREBAY_PROVIDER_HANDLE_RESPONSE &&
              strcmp(answer.response->content[0].text, SAID[index]) == 0);
        world_release(&world, &answer);
        world_close(&world);
    }
}

static void expect_streamed(const char *model, const char *key, const char *const *chunks, size_t count,
                            const char *said) {
    provider_world world;
    read_reply reply;
    char id[8];
    snprintf(id, sizeof id, "%.*s", (int)strcspn(model, "/"), model);
    world_open(&world);
    world_give_key(&world, id, key);
    world_script(&world, 200, chunks, count);
    forebay_provider_stream *stream = open_stream(&world, model, 1);
    read_stream(&world, stream, &reply);
    if (strncmp(reply.text, said, strlen(said)) != 0 || strstr(reply.text, key) != NULL) {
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

static void a_key_split_between_two_pieces_of_a_stream_is_hidden(void) {
    static const char REST[] = "3456 there\"}}]}\n\n" OPENAI_STREAM_END;
    static const char REST_ALIKE[] = "ing there\"}}]}\n\n" OPENAI_STREAM_END;
    const char *const split[] = {
        "data: {\"id\":\"r1\",\"choices\":[{\"index\":0,\"delta\":{\"content\":\"see secret-k",
        "ey-12",
        REST};
    const char *const alike[] = {
        "data: {\"id\":\"r1\",\"choices\":[{\"index\":0,\"delta\":{\"content\":\"see secret-k",
        REST_ALIKE};
    expect_streamed("open/small", WORLD_KEY, split, 3, "see ***************** there.");
    expect_streamed("open/small", WORLD_KEY, alike, 2, "see secret-king there.");
}

int main(void) {
    spisor_json_use_library_allocator();
    a_key_in_a_header_is_hidden();
    a_key_in_a_body_is_hidden_however_json_writes_it();
    the_part_of_a_key_a_body_is_cut_at_is_hidden();
    a_short_key_is_hidden_where_it_stands_alone();
    a_whole_answer_loses_a_long_key_and_keeps_a_short_one();
    a_stream_s_errors_hide_the_key();
    a_key_split_between_two_pieces_of_a_stream_is_hidden();
    return check_summary("secret_test");
}
