/**
 * @file
 * How long a provider's key cools: every way a vendor names a wait, the most one may last, what a restart, a clock
 * set back and a success that comes late do to it, and what a refused key answers meanwhile.
 */

#include "answers.h"

#include <math.h>

#define WAIT_LIMIT_MILLISECONDS (31 * 86400000.0)
#define ONE_DAY_MILLISECONDS 86400000.0
#define RETRY_INFO "{\"@type\":\"type.googleapis.com/google.rpc.RetryInfo\",\"retryDelay\":\""

/** A 429 of `model` with up to two headers and a body, and the wait it names; the clock says 2023-11-14 22:13:20. */
typedef struct named_wait {
    const char *label;
    const char *model;
    const char *headers[4];
    const char *body;
    double wait;
} named_wait;

static const named_wait NAMED[] = {
    {"seconds", "open/small", {"retry-after", "30"}, "{}", 30000},
    {"an http date", "open/small", {"retry-after", "Tue, 14 Nov 2023 23:13:20 GMT"}, "{}", 3600000},
    {"an rfc 850 date", "open/small", {"retry-after", "Tuesday, 14-Nov-23 23:13:20 GMT"}, "{}", 3600000},
    {"an asctime date", "open/small", {"retry-after", "Tue Nov 14 23:13:20 2023"}, "{}", 3600000},
    {"an http date in another zone's name", "open/small", {"retry-after", "Tue, 14 Nov 2023 23:13:20 UTC"}, "{}",
     3600000},
    {"an http date by its offset", "open/small", {"retry-after", "Tue, 14 Nov 2023 23:13:20 +0000"}, "{}", 3600000},
    {"an http date in lower case", "open/small", {"retry-after", " tue, 14 nov 2023 23:13:20 gmt "}, "{}", 3600000},
    {"milliseconds", "open/small", {"retry-after-ms", "1500"}, "{}", 1500},
    {"a request limit", "open/small", {"x-ratelimit-reset-requests", "6m0s"}, "{}", 360000},
    {"a token limit", "open/small", {"x-ratelimit-reset-tokens", "1h2m59.56s"}, "{}", 3779560},
    {"a project's token limit", "open/small", {"x-ratelimit-reset-project-tokens", "120ms"}, "{}", 120},
    {"the longer of two", "open/small",
     {"x-ratelimit-reset-requests", "1s", "x-ratelimit-reset-tokens", "6m0s"}, "{}", 360000},
    {"seconds before a limit's reset", "open/small",
     {"retry-after", "2", "x-ratelimit-reset-requests", "6m0s"}, "{}", 2000},
    {"a time in milliseconds", "open/small", {"x-ratelimit-reset", "1700000060000"}, "{}", 60000},
    {"anthropic's requests", "ant/opus", {"anthropic-ratelimit-requests-reset", "2023-11-14T22:14:20Z"}, "{}", 60000},
    {"anthropic's input tokens", "ant/opus",
     {"anthropic-ratelimit-input-tokens-reset", "2023-11-14T23:14:20.5+01:00"}, "{}", 60500},
    {"anthropic's subscription", "ant/opus", {"anthropic-ratelimit-unified-reset", "1700003600"}, "{}", 3600000},
    {"anthropic's spend cap", "ant/opus", {NULL},
     "{\"type\":\"error\",\"error\":{\"type\":\"rate_limit_error\",\"message\":\"m\",\"details\":"
     "{\"error_code\":\"enforced_spend_limit_reached\"}}}", 1388800000.0},
    {"seconds beside a subscription's reset gone by", "ant/opus",
     {"anthropic-ratelimit-unified-reset", "1699999000", "retry-after", "30"}, "{}", 30000},
    {"google's retry info", "gem/flash", {NULL}, "{\"error\":{\"code\":429,\"details\":[{\"@type\":\"x\"},"
     RETRY_INFO "45s\"}]}}", 45000},
    {"google's fraction", "gem/flash", {NULL}, "[{\"error\":{\"code\":429,\"details\":[" RETRY_INFO "3.5s\"}]}}]",
     3500},
    {"a hundred years", "open/small", {"retry-after", "3153600000"}, "{}", WAIT_LIMIT_MILLISECONDS},
    {"a date past it", "open/small", {"retry-after", "Tue, 14 Nov 2090 23:13:20 GMT"}, "{}", WAIT_LIMIT_MILLISECONDS},
};

/** Texts that name no wait, so the key cools for the 7.5 seconds of a limit without one. */
static const named_wait UNNAMED[] = {
    {"nothing", "open/small", {NULL}, "", 0},
    {"zero", "open/small", {"retry-after", "0"}, "{}", 0},
    {"a negative", "open/small", {"retry-after", "-5"}, "{}", 0},
    {"a date gone by", "open/small", {"retry-after", "Tue, 14 Nov 2023 21:13:20 GMT"}, "{}", 0},
    {"a day no month has", "open/small", {"retry-after", "Tue, 31 Nov 2023 23:13:20 GMT"}, "{}", 0},
    {"a date in a zone of its own", "open/small", {"retry-after", "Tue, 14 Nov 2023 23:13:20 CET"}, "{}", 0},
    {"no date", "open/small", {"retry-after", "tomorrow"}, "{}", 0},
    {"no unit", "open/small", {"x-ratelimit-reset-requests", "6"}, "{}", 0},
    {"another unit", "open/small", {"x-ratelimit-reset-requests", "6w"}, "{}", 0},
    {"a time in seconds", "open/small", {"x-ratelimit-reset", "60"}, "{}", 0},
    {"no time", "ant/opus", {"anthropic-ratelimit-requests-reset", "2023-11-14"}, "{}", 0},
    {"another detail", "gem/flash", {NULL}, "{\"error\":{\"details\":[{\"retryDelay\":45},7]}}", 0},
};

static void limit_with(connector_world *world, const named_wait *named, int64_t status,
                       forebay_connector_handle_answer *answer) {
    static const char *chunks[1];
    chunks[0] = named->body;
    world_script(world, status, chunks, 1);
    for (size_t index = 0; index < 2; index++) {
        world->http.script.header_names[index] = named->headers[2 * index];
        world->http.script.header_values[index] = named->headers[2 * index + 1];
    }
    CHECK(world_handle(world, named->model, 0, 1, answer) == SPISOR_OK);
}

/** A limit may be raised long before the time it names, so the provider is asked again after a day. */
static void a_named_wait_is_told_and_kept_for_a_day_at_most(void) {
    for (size_t index = 0; index < sizeof NAMED / sizeof NAMED[0]; index++) {
        connector_world world;
        forebay_connector_handle_answer answer;
        int failures = check_failures;
        world_open(&world);
        limit_with(&world, &NAMED[index], 429, &answer);
        expect_wait(&answer, NAMED[index].wait);
        world_release(&world, &answer);
        expect_cooling(&world, NAMED[index].model, fmin(NAMED[index].wait, ONE_DAY_MILLISECONDS));
        world_close(&world);
        if (check_failures != failures) {
            check_fail(NAMED[index].label, "is not the wait that was kept");
        }
    }
}

static void what_names_no_wait_cools_briefly(void) {
    for (size_t index = 0; index < sizeof UNNAMED / sizeof UNNAMED[0]; index++) {
        connector_world world;
        forebay_connector_handle_answer answer;
        world_open(&world);
        limit_with(&world, &UNNAMED[index], 429, &answer);
        if (answer.failure == NULL || answer.failure->has_retry_after) {
            check_fail(UNNAMED[index].label, "was read as a wait");
        }
        world_release(&world, &answer);
        expect_cooling(&world, UNNAMED[index].model, 7500);
        world_close(&world);
    }
}

/** A 429 that says what is left of two limits, `requests_left` until 6m0s and `tokens_left` until 4s from now. */
static void expect_wait_with_left(const char *requests_left, const char *tokens_left, double wait) {
    connector_world world;
    forebay_connector_handle_answer answer;
    world_open(&world);
    world_script(&world, 429, NULL, 0);
    fake_script *script = &world.http.script;
    script->header_names[0] = "x-ratelimit-reset-requests";
    script->header_values[0] = "6m0s";
    script->header_names[1] = "x-ratelimit-remaining-requests";
    script->header_values[1] = requests_left;
    script->header_names[2] = "x-ratelimit-reset-tokens";
    script->header_values[2] = "4s";
    script->header_names[3] = "x-ratelimit-remaining-tokens";
    script->header_values[3] = tokens_left;
    CHECK(world_handle(&world, "open/small", 0, 1, &answer) == SPISOR_OK);
    expect_wait(&answer, wait);
    world_release(&world, &answer);
    world_close(&world);
}

/** With room left in every limit none of them ended the request, so the first to give more is as good as any. */
static void a_limit_with_room_left_is_waited_for_only_when_none_is_used_up(void) {
    expect_wait_with_left("59", "0", 4000);
    expect_wait_with_left("0", "59", 360000);
    expect_wait_with_left("0", "0", 360000);
    expect_wait_with_left("59", "59", 4000);
}

static void a_limit_s_reset_is_no_wait_of_another_failure(void) {
    static const named_wait OVERLOADED = {"", "open/small", {"x-ratelimit-reset-requests", "6m0s"}, "{}", 0};
    static const named_wait DATED = {
        "", "open/small", {"retry-after", "Tue, 14 Nov 2023 23:13:20 GMT"}, "{}", 0};
    connector_world world;
    forebay_connector_handle_answer answer;
    world_open(&world);
    limit_with(&world, &OVERLOADED, 503, &answer);
    CHECK(answer.failure != NULL && answer.failure->has_retry_after == 0);
    world_release(&world, &answer);
    limit_with(&world, &DATED, 503, &answer);
    expect_wait(&answer, 3600000);
    world_release(&world, &answer);
    expect_served(&world, "open/small", OPENAI_WHOLE);
    world_close(&world);
}

static void limit_for_a_minute(connector_world *world) {
    static const named_wait MINUTE = {"", "open/small", {"retry-after", "60"}, "{}", 60000};
    forebay_connector_handle_answer answer;
    limit_with(world, &MINUTE, 429, &answer);
    expect_wait(&answer, 60000);
    world_release(world, &answer);
}

/** Another process over the same folder, as after a restart. */
static void restart(connector_world *world) {
    custom_connector_close(world->connector);
    world->connector = custom_connector_open(&world->hooks);
    CHECK(world->connector != NULL);
    world->definition = &world->connector->definition;
}

static void a_clock_set_back_neither_lengthens_nor_clears_a_cooldown(void) {
    connector_world world;
    double began = world_clock;
    world_open(&world);
    limit_for_a_minute(&world);
    world_clock += 20000;
    expect_cooling(&world, "open/small", 40000);
    restart(&world);
    world_clock -= ONE_DAY_MILLISECONDS;
    expect_cooling(&world, "open/small", 40000);
    world_clock += 10000;
    restart(&world);
    expect_cooling(&world, "open/small", 30000);
    world_clock -= 5000;
    expect_cooling(&world, "open/small", 30000);
    world_clock += 30000;
    expect_served(&world, "open/small", OPENAI_WHOLE);
    world_clock = began;
    world_close(&world);
}

static void a_clock_set_back_revives_no_cooldown_that_ended(void) {
    connector_world world;
    double began = world_clock;
    world_open(&world);
    limit_for_a_minute(&world);
    world_clock += 61000;
    expect_served(&world, "open/small", OPENAI_WHOLE);
    world_clock -= ONE_DAY_MILLISECONDS;
    expect_served(&world, "open/small", OPENAI_WHOLE);
    limit_for_a_minute(&world);
    expect_cooling(&world, "open/small", 60000);
    world_clock = began;
    world_close(&world);
}

static void be_limited_meanwhile(void *data) {
    limit_for_a_minute(data);
}

static void a_success_that_began_before_the_limit_does_not_clear_it(void) {
    connector_world world;
    forebay_connector_handle_answer answer;
    const char *chunks[] = {OPENAI_WHOLE};
    world_open(&world);
    world_script(&world, 200, chunks, 1);
    world.http.script.meanwhile = be_limited_meanwhile;
    world.http.script.meanwhile_data = &world;
    CHECK(world_handle(&world, "open/small", 0, 1, &answer) == SPISOR_OK);
    CHECK(answer.kind == FOREBAY_CONNECTOR_HANDLE_RESPONSE);
    world_release(&world, &answer);
    expect_cooling(&world, "open/small", 60000);
    world_close(&world);
}

static void a_refused_key_answers_401_whatever_the_vendor_did(uint32_t status) {
    connector_world world;
    forebay_connector_handle_answer answer;
    double began = world_clock;
    world_open(&world);
    const char *chunks[] = {"{\"error\":{\"code\":\"invalid_api_key\"}}"};
    world_script(&world, status, chunks, 1);
    CHECK(world_handle(&world, "open/small", 0, 1, &answer) == SPISOR_OK);
    CHECK(answer.failure != NULL && answer.failure->status == 401 && strcmp(answer.failure->body, chunks[0]) == 0);
    world_release(&world, &answer);
    world_clock += 100;
    int opened = world.http.opened;
    CHECK(world_handle(&world, "open/small", 0, 1, &answer) == SPISOR_OK);
    expect_own_failure(&answer, 401, "FOREBAY_REPLY_API_ERROR", "refused the key");
    expect_wait(&answer, 650);
    CHECK(world.http.opened == opened);
    CHECK(answer.failure != NULL && !routing_falls_back_on(answer.failure));
    world_release(&world, &answer);
    world_clock += 650;
    expect_served(&world, "open/small", OPENAI_WHOLE);
    world_clock = began;
    world_close(&world);
}

static void a_limit_during_a_refusal_s_cooldown_answers_as_a_limit(void) {
    connector_world world;
    forebay_connector_handle_answer answer;
    world_open(&world);
    world_script(&world, 401, NULL, 0);
    world.http.script.meanwhile = be_limited_meanwhile;
    world.http.script.meanwhile_data = &world;
    CHECK(world_handle(&world, "open/small", 0, 1, &answer) == SPISOR_OK);
    CHECK(answer.failure != NULL && answer.failure->status == 401);
    world_release(&world, &answer);
    expect_cooling(&world, "open/small", 60000);
    world_close(&world);
}

int main(void) {
    spisor_json_use_library_allocator();
    a_named_wait_is_told_and_kept_for_a_day_at_most();
    what_names_no_wait_cools_briefly();
    a_limit_with_room_left_is_waited_for_only_when_none_is_used_up();
    a_limit_s_reset_is_no_wait_of_another_failure();
    a_clock_set_back_neither_lengthens_nor_clears_a_cooldown();
    a_clock_set_back_revives_no_cooldown_that_ended();
    a_success_that_began_before_the_limit_does_not_clear_it();
    a_refused_key_answers_401_whatever_the_vendor_did(400);
    a_refused_key_answers_401_whatever_the_vendor_did(401);
    a_refused_key_answers_401_whatever_the_vendor_did(403);
    a_limit_during_a_refusal_s_cooldown_answers_as_a_limit();
    return check_summary("cooldown_test");
}
