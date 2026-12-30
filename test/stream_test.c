/**
 * @file
 * The streams a request is answered with, read event by event, and cancellation from another thread: while the request
 * waits for its answer, while a stream waits for its next bytes, and against requests coming and going.
 */

#include "connector_call.h"
#include "answers.h"

#define CANCELLED "custom-connector: the request was cancelled"
#define RACING_REQUESTS 200

static void streams_events_across_any_split_and_ends(void) {
    connector_world world;
    read_reply reply;
    world_open(&world);
    world_script(&world, 200, OPENAI_STREAM, 3);
    forebay_connector_stream *stream = open_stream(&world, "open/small", 1);
    CHECK(strstr(world.http.body, "\"stream\":true") != NULL);
    read_stream(&world, stream, &reply);
    CHECK(reply.ended == FOREBAY_CONNECTOR_NEXT_END && strcmp(reply.text, "Hi there.") == 0);
    read_stream(&world, stream, &reply);
    CHECK(reply.ended == FOREBAY_CONNECTOR_NEXT_END && reply.text[0] == '\0');
    end_stream(&world, stream);
    world_close(&world);
}

static void streams_gemini(void) {
    static const char *const CHUNKS[] = {
        "data: {\"responseId\":\"r\",\"modelVersion\":\"flash-1\",\"candidates\":[{\"content\":{\"role\":\"model\","
        "\"parts\":[{\"text\":\"Hi\"}]}}]}\r\n\r\n",
        "data: {\"candidates\":[{\"content\":{\"parts\":[{\"text\":\" there\"}]},\"finishReason\":\"STOP\"}]}"};
    connector_world world;
    read_reply reply;
    world_open(&world);
    world_script(&world, 200, CHUNKS, 2);
    forebay_connector_stream *stream = open_stream(&world, "gem/flash", 1);
    CHECK(strcmp(world.http.url, "POST https://gem.example/v1beta/models/flash:streamGenerateContent?alt=sse") == 0);
    read_stream(&world, stream, &reply);
    CHECK(reply.ended == FOREBAY_CONNECTOR_NEXT_END && strcmp(reply.text, "Hi there.") == 0);
    end_stream(&world, stream);
    world_close(&world);
}

static void streams_anthropic(void) {
    static const char *const CHUNKS[] = {
        "event: message_start\ndata: {\"type\":\"message_start\",\"message\":{\"id\":\"r\",\"model\":\"opus-1\","
        "\"role\":\"assistant\"}}\n\nevent: ping\ndata: {\"type\":\"ping\"}\n\n",
        "data: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"text_delta\",\"text\":\"Hi there\"}}"
        "\n\n",
        "data: {\"type\":\"message_stop\"}\n\n"};
    connector_world world;
    read_reply reply;
    world_open(&world);
    world_script(&world, 200, CHUNKS, 3);
    forebay_connector_stream *stream = open_stream(&world, "ant/opus", 1);
    CHECK(strcmp(world.http.header_lines, "anthropic-version: 2023-06-01\n") == 0);
    read_stream(&world, stream, &reply);
    CHECK(reply.ended == FOREBAY_CONNECTOR_NEXT_END && strcmp(reply.text, "Hi there.") == 0);
    end_stream(&world, stream);
    world_close(&world);
}

static void a_stream_that_breaks_gives_its_events_then_its_failure(void) {
    connector_world world;
    read_reply reply;
    world_open(&world);
    world_script(&world, 200, OPENAI_STREAM, 2);
    world.http.script.refuse_read = "nothing came for 600 seconds";
    forebay_connector_stream *stream = open_stream(&world, "open/small", 1);
    read_stream(&world, stream, &reply);
    CHECK(reply.ended == FOREBAY_CONNECTOR_NEXT_FAILURE && strcmp(reply.text, "Hi there") == 0);
    CHECK(strcmp(reply.failure, "custom-connector: the provider's stream broke: nothing came for 600 seconds") == 0);
    read_stream(&world, stream, &reply);
    CHECK(reply.ended == FOREBAY_CONNECTOR_NEXT_FAILURE && reply.text[0] == '\0');
    end_stream(&world, stream);
    world_close(&world);
}

static void a_stream_that_is_cut_says_so(void) {
    static const char *const MODELS[] = {"open/small", "gem/flash", "ant/opus"};
    static const char OPENAI_CUT[] = OPENAI_STREAM_START OPENAI_STREAM_REST;
    static const char ANTHROPIC_CUT[] =
        "data: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"text_delta\",\"text\":\"Hi there\"}}"
        "\n\ndata: {\"type\":\"mess";
    const char *const cut[] = {
        OPENAI_CUT, "data: {\"candidates\":[{\"content\":{\"parts\":[{\"text\":\"Hi there\"}]}}]}\n\n", ANTHROPIC_CUT};
    for (size_t index = 0; index < 3; index++) {
        static const char SAID[] = "Hi therethe stream ended before";
        connector_world world;
        read_reply reply;
        world_open(&world);
        world_script(&world, 200, &cut[index], 1);
        forebay_connector_stream *stream = open_stream(&world, MODELS[index], 1);
        read_stream(&world, stream, &reply);
        if (strncmp(reply.text, SAID, sizeof SAID - 1) != 0) {
            check_fail(MODELS[index], "a cut stream said \"%s\"", reply.text);
        }
        end_stream(&world, stream);
        world_close(&world);
    }
}

/** Nothing of it has reached the client yet, so a status can still say what is wrong. */
static void a_stream_that_never_began_is_a_502(void) {
    static const char *const BODIES[] = {NULL, "\r\n\r\n", "<html>\n<body>login</body>\n\n</html>\n\n"};
    for (size_t index = 0; index < 3; index++) {
        connector_world world;
        forebay_connector_handle_answer answer;
        world_open(&world);
        world_script(&world, 200, &BODIES[index], BODIES[index] == NULL ? 0 : 1);
        CHECK(world_handle(&world, "ant/opus", 1, 1, &answer) == SPISOR_OK);
        expect_own_failure(&answer, 502, "FOREBAY_REPLY_PROVIDER_FAILURE", "is not in its format");
        end_stream(&world, answer.stream);
        world_release(&world, &answer);
        world_close(&world);
    }
}

static void a_stream_that_never_completes_an_event_is_broken_at_the_limit(void) {
    static const char *const ENDLESS[] = {"data: aaaaaaaaaa", "aaaaaaaaaaaaaaaa", "aaaaaaaaaaaaaaaa", "never read"};
    connector_world world;
    read_reply reply;
    world_open(&world);
    world_set(&world, "{\"body_limit_bytes\": 40}");
    world_script(&world, 200, ENDLESS, 4);
    forebay_connector_stream *stream = open_stream(&world, "open/small", 1);
    read_stream(&world, stream, &reply);
    CHECK(reply.ended == FOREBAY_CONNECTOR_NEXT_FAILURE && strstr(reply.failure, "body_limit_bytes") != NULL);
    CHECK(world.http.next_chunk == 3);
    end_stream(&world, stream);
    world_close(&world);
}

static void a_stream_released_before_its_end_leaves_nothing_held(void) {
    connector_world world;
    world_open(&world);
    world_script(&world, 200, OPENAI_STREAM, 3);
    forebay_connector_stream *stream = open_stream(&world, "open/small", 1);
    forebay_connector_next_answer next = SPISOR_INIT(forebay_connector_next_answer);
    CHECK(connector_next(world.definition, stream, &next) == SPISOR_OK);
    CHECK(next.kind == FOREBAY_CONNECTOR_NEXT_EVENT && next.event->kind == FOREBAY_IR_EVENT_MESSAGE_START);
    CHECK(world.http.live_responses == 1 && world.http.live_bodies == 1);
    end_stream(&world, stream);
    end_stream(&world, NULL);
    world_close(&world);
}

/** A request made on a thread of its own, for a test that cancels it from another. */
typedef struct asking {
    connector_world *world;
    const char *model;
    uint64_t token;
    forebay_connector_handle_answer answer;
    spisor_status status;
} asking;

static void ask_on_thread(void *data) {
    asking *call = data;
    call->status = world_handle(call->world, call->model, 0, call->token, &call->answer);
}

static void a_cancel_ends_a_request_waiting_for_its_answer(void) {
    connector_world world;
    test_thread thread;
    world_open(&world);
    world_script(&world, 200, NULL, 0);
    world.http.script.hold_open = 1;
    asking call = {&world, "open/small", 7, {0}, SPISOR_OK};
    CHECK(start_test_thread(&thread, ask_on_thread, &call));
    fake_wait_until_held(&world.http);
    world_cancel(&world, 8);
    world_cancel(&world, 7);
    join_test_thread(&thread);
    CHECK(call.status == SPISOR_OK);
    expect_thrown(&call.answer, CANCELLED);
    CHECK(strstr(world.log, "info " CANCELLED) != NULL);
    world_release(&world, &call.answer);
    world_close(&world);
}

static void ask_for_a_stream_on_thread(void *data) {
    asking *call = data;
    call->status = world_handle(call->world, call->model, 1, call->token, &call->answer);
}

/** With `pings`, what comes until then is comments, which may stand before a body as well as before a stream. */
static void a_cancel_ends_a_request_waiting_for_its_stream_s_first_byte(const char *pings) {
    connector_world world;
    test_thread thread;
    world_open(&world);
    world_script(&world, 200, NULL, 0);
    world.http.script.hold_read = pings == NULL;
    world.http.script.repeat_until_cancelled = pings;
    asking call = {&world, "open/small", 7, {0}, SPISOR_OK};
    CHECK(start_test_thread(&thread, ask_for_a_stream_on_thread, &call));
    fake_wait_until_held(&world.http);
    world_cancel(&world, 7);
    join_test_thread(&thread);
    expect_thrown(&call.answer, CANCELLED);
    end_stream(&world, call.answer.stream);
    world_release(&world, &call.answer);
    world_close(&world);
}

static void a_cancel_ends_a_whole_answer_being_read(int64_t status) {
    connector_world world;
    test_thread thread;
    world_open(&world);
    world_script(&world, status, NULL, 0);
    world.http.script.hold_read = 1;
    asking call = {&world, "open/small", 7, {0}, SPISOR_OK};
    CHECK(start_test_thread(&thread, ask_on_thread, &call));
    fake_wait_until_held(&world.http);
    world_cancel(&world, 7);
    join_test_thread(&thread);
    expect_thrown(&call.answer, CANCELLED);
    world_release(&world, &call.answer);
    world_close(&world);
}

typedef struct reading {
    connector_world *world;
    forebay_connector_stream *stream;
    read_reply reply;
} reading;

static void read_on_thread(void *data) {
    reading *call = data;
    read_stream(call->world, call->stream, &call->reply);
}

/** Cancels the stream's token from here while a thread reads it, which then ends it as cancelled after `said`. */
static void cancel_while_reading(connector_world *world, const char *said) {
    test_thread thread;
    reading call = {world, open_stream(world, "open/small", 7), {0}};
    CHECK(start_test_thread(&thread, read_on_thread, &call));
    fake_wait_until_held(&world->http);
    world_cancel(world, 8);
    world_cancel(world, 7);
    join_test_thread(&thread);
    CHECK(call.reply.ended == FOREBAY_CONNECTOR_NEXT_FAILURE && strcmp(call.reply.text, said) == 0);
    CHECK(strcmp(call.reply.failure, CANCELLED) == 0);
    world_cancel(world, 7);
    read_stream(world, call.stream, &call.reply);
    CHECK(call.reply.ended == FOREBAY_CONNECTOR_NEXT_FAILURE && call.reply.text[0] == '\0');
    end_stream(world, call.stream);
    world_cancel(world, 7);
}

static void a_cancel_ends_a_stream_waiting_for_its_next_bytes(void) {
    connector_world world;
    world_open(&world);
    world_script(&world, 200, OPENAI_STREAM, 2);
    world.http.script.hold_read = 1;
    cancel_while_reading(&world, "Hi there");
    world_close(&world);
}

/** A ping yields no event, so the `next` that reads them waits though bytes come. */
static void a_cancel_ends_a_stream_that_only_gets_pings(void) {
    connector_world world;
    world_open(&world);
    world_script(&world, 200, OPENAI_STREAM, 2);
    world.http.script.repeat_until_cancelled = ": ping\n\n";
    cancel_while_reading(&world, "Hi there");
    world_close(&world);
}

static void a_cancel_between_two_reads_ends_the_stream(void) {
    connector_world world;
    read_reply reply;
    world_open(&world);
    world_script(&world, 200, OPENAI_STREAM, 3);
    forebay_connector_stream *stream = open_stream(&world, "open/small", 7);
    world_cancel(&world, 7);
    read_stream(&world, stream, &reply);
    CHECK(reply.ended == FOREBAY_CONNECTOR_NEXT_FAILURE && strcmp(reply.failure, CANCELLED) == 0);
    end_stream(&world, stream);
    world_close(&world);
}

/** Cancels one token over and over until told to stop. */
typedef struct cancelling {
    connector_world *world;
    spisor_mutex lock;
    int stop;
} cancelling;

static void cancel_on_thread(void *data) {
    cancelling *call = data;
    for (int stop = 0; !stop;) {
        world_cancel(call->world, 7);
        spisor_mutex_lock(&call->lock);
        stop = call->stop;
        spisor_mutex_unlock(&call->lock);
    }
}

/** Every request racing its own cancellations is either served or thrown as cancelled, and holds nothing after. */
static void a_cancel_racing_a_request_leaves_it_whole_or_cancelled(void) {
    connector_world world;
    test_thread thread;
    const char *chunks[] = {OPENAI_WHOLE};
    world_open(&world);
    world_script(&world, 200, chunks, 1);
    cancelling racing = {&world, SPISOR_MUTEX_INIT, 0};
    CHECK(start_test_thread(&thread, cancel_on_thread, &racing));
    for (int index = 0; index < RACING_REQUESTS; index++) {
        forebay_connector_handle_answer answer;
        CHECK(world_handle(&world, "open/small", 0, 7, &answer) == SPISOR_OK);
        if (answer.kind != FOREBAY_CONNECTOR_HANDLE_RESPONSE) {
            expect_thrown(&answer, CANCELLED);
        }
        world_release(&world, &answer);
    }
    spisor_mutex_lock(&racing.lock);
    racing.stop = 1;
    spisor_mutex_unlock(&racing.lock);
    join_test_thread(&thread);
    world_close(&world);
}

static void a_cancel_of_an_unknown_or_answered_token_changes_nothing(void) {
    connector_world world;
    world_open(&world);
    world_cancel(&world, 1);
    expect_served(&world, "open/small", OPENAI_WHOLE);
    world_cancel(&world, 1);
    expect_served(&world, "open/small", OPENAI_WHOLE);
    world_close(&world);
}

int main(void) {
    spisor_json_use_library_allocator();
    streams_events_across_any_split_and_ends();
    streams_gemini();
    streams_anthropic();
    a_stream_that_breaks_gives_its_events_then_its_failure();
    a_stream_that_is_cut_says_so();
    a_stream_that_never_began_is_a_502();
    a_stream_that_never_completes_an_event_is_broken_at_the_limit();
    a_stream_released_before_its_end_leaves_nothing_held();
    a_cancel_ends_a_request_waiting_for_its_answer();
    a_cancel_ends_a_request_waiting_for_its_stream_s_first_byte(NULL);
    a_cancel_ends_a_request_waiting_for_its_stream_s_first_byte(": ping\n\n");
    a_cancel_ends_a_whole_answer_being_read(200);
    a_cancel_ends_a_whole_answer_being_read(500);
    a_cancel_ends_a_stream_waiting_for_its_next_bytes();
    a_cancel_ends_a_stream_that_only_gets_pings();
    a_cancel_between_two_reads_ends_the_stream();
    a_cancel_racing_a_request_leaves_it_whole_or_cancelled();
    a_cancel_of_an_unknown_or_answered_token_changes_nothing();
    return check_summary("stream_test");
}
