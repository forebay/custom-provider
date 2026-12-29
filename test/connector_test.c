/**
 * @file
 * This plugin's `forebay.connector` called as a proxy calls it: the catalog, every way a request is answered whole,
 * what is sent upstream, and what the provider's key hears.
 */

#include "answers.h"
#include "text.h"

static void expect_text_response(const forebay_connector_handle_answer *answer, const char *model) {
    const forebay_ir_response *response = answer->response;
    if (answer->kind != FOREBAY_CONNECTOR_HANDLE_RESPONSE || response == NULL || response->content_count != 1 ||
        strcmp(response->content[0].text, "Hi there") != 0 || strcmp(response->model, model) != 0 ||
        strcmp(response->stop_reason, "end_turn") != 0) {
        check_fail(model, "expected its response, got kind %u: %s", answer->kind,
                   answer->failure == NULL ? "(no failure)" : answer->failure->body);
    }
}

/** Expects one request sent, its key in the secret line and nowhere else, asking for the model without its provider. */
static void expect_sent(const connector_world *world, const char *url, const char *secret) {
    const fake_http *http = &world->http;
    if (http->opened != 1 || strcmp(http->url, url) != 0 || strcmp(http->secret_line, secret) != 0) {
        check_fail(url, "sent %d requests, the last %s with %s", http->opened, http->url, http->secret_line);
    }
    CHECK(strstr(http->body, "Hello?") != NULL && strstr(http->body, WORLD_KEY) == NULL);
    CHECK(strstr(http->url, WORLD_KEY) == NULL && strstr(http->header_lines, WORLD_KEY) == NULL);
    CHECK(strchr(http->body, '/') == NULL);
}

static void has_every_operation_of_the_contract(void) {
    connector_world world;
    world_open(&world);
    const forebay_connector_definition *definition = world.definition;
    CHECK(definition->size == sizeof *definition && definition->context != NULL);
    CHECK(definition->models != NULL && definition->handle != NULL && definition->next != NULL);
    CHECK(definition->release_stream != NULL && definition->release_models_answer != NULL);
    CHECK(definition->release_handle_answer != NULL && definition->release_refusal != NULL);
    CHECK(definition->cancel != NULL);
    world_close(&world);
}

static void offers_the_usable_providers_models_and_logs_the_skipped_one(void) {
    connector_world world;
    world_open(&world);
    forebay_connector_models_answer answer = SPISOR_INIT(forebay_connector_models_answer);
    CHECK(world.definition->models(world.definition->context, &answer, NULL) == SPISOR_OK);
    CHECK(answer.model_count == 3 && strcmp(answer.models[1].id, "gem/flash") == 0);
    CHECK(answer.default_model == NULL);
    CHECK(strstr(world.log, "warn custom-connector skips the provider broken: at least one model id") != NULL);
    world.definition->release_models_answer(world.definition->context, &answer);
    CHECK(answer.storage == NULL && answer.size == sizeof answer);
    world_close(&world);
}

/** A proxy keeps back what tells a user's conversations apart, unless a provider's service cannot do without it. */
static void asks_for_the_headers_its_providers_take_from_the_client(void) {
    connector_world world;
    forebay_connector_models_answer answer = SPISOR_INIT(forebay_connector_models_answer);
    world_open(&world);
    CHECK(world.definition->models(world.definition->context, &answer, NULL) == SPISOR_OK);
    CHECK(answer.asked_header_count == 1 && strcmp(answer.asked_headers[0], "anthropic-beta") == 0);
    world.definition->release_models_answer(world.definition->context, &answer);
    world_set(&world, "{\"providers\": ["
                      "{\"id\": \"quark\", \"baseUrl\": \"https://quark.example/v1\", \"format\": \"openai\", \"models\": [\"a\"], "
                      "\"headers\": [{\"name\": \"x-talk\", \"from\": [\"X-Talk\", \"x-other-talk\"]}, "
                      "{\"name\": \"x-agent\", \"value\": \"forebay\"}]}, "
                      "{\"id\": \"lepton\", \"baseUrl\": \"https://lepton.example/v1\", \"format\": \"openai\", \"models\": [\"b\"], "
                      "\"headers\": [{\"name\": \"x-room\", \"from\": [\"x-talk\"]}]}]}");
    CHECK(world.definition->models(world.definition->context, &answer, NULL) == SPISOR_OK);
    CHECK(answer.asked_header_count == 2 && strcmp(answer.asked_headers[0], "x-talk") == 0 &&
          strcmp(answer.asked_headers[1], "x-other-talk") == 0);
    world.definition->release_models_answer(world.definition->context, &answer);
    CHECK(answer.asked_headers == NULL);
    world_close(&world);
}

static void list_models(connector_world *world) {
    forebay_connector_models_answer answer = SPISOR_INIT(forebay_connector_models_answer);
    CHECK(world->definition->models(world->definition->context, &answer, NULL) == SPISOR_OK);
    world->definition->release_models_answer(world->definition->context, &answer);
}

static size_t times_logged(const connector_world *world, const char *part) {
    size_t times = 0;
    for (const char *at = strstr(world->log, part); at != NULL; at = strstr(at + 1, part)) {
        times++;
    }
    return times;
}

/** A key put into the wrong member would else stay in a file that is kept and shown around. */
static void logs_nothing_as_it_was_typed_into_the_setting(const char *provider, const char *part) {
    connector_world world;
    char settings[1024];
    snprintf(settings, sizeof settings, "{\"providers\": [%s]}", provider);
    world_open(&world);
    world_set(&world, settings);
    list_models(&world);
    if (times_logged(&world, part) != 1 || times_logged(&world, "typed") != 0 || times_logged(&world, "\n") != 1) {
        check_fail(provider, "logged %s", world.log);
    }
    world_close(&world);
}

static void warns_of_an_provider_once_until_the_setting_changes(void) {
    static const char SKIPPED[] = "skips the provider broken";
    connector_world world;
    world_open(&world);
    list_models(&world);
    list_models(&world);
    CHECK(times_logged(&world, SKIPPED) == 1);
    world_set(&world, "{\"providers\": [{\"id\": \"broken\", \"baseUrl\": \"\", \"format\": \"openai\", \"models\": []}]}");
    list_models(&world);
    list_models(&world);
    CHECK(times_logged(&world, SKIPPED) == 2 && times_logged(&world, "base URL is required") == 1);
    world_set(&world, WORLD_PROVIDERS);
    list_models(&world);
    CHECK(times_logged(&world, SKIPPED) == 3);
    world_close(&world);
}

static void a_line_holds_a_name_plain_and_cut(void) {
    char name[TEXT_NAME_IN_LINE + 20];
    memset(name, 'n', sizeof name);
    name[sizeof name - 1] = '\0';
    char *line = text_line_about("asks ", name, " again");
    CHECK(line != NULL && strlen(line) == strlen("asks  again") + TEXT_NAME_IN_LINE);
    spisor_memory_release(line);
    line = text_line_about("asks ", "a\r\n[INFO] b", " again");
    CHECK(line != NULL && strcmp(line, "asks a[INFO] b again") == 0);
    spisor_memory_release(line);
}

static void serves_a_private_address_over_plain_http_and_logs_who_can_read_it(void) {
    connector_world world;
    world_open(&world);
    world_set(&world, WORLD_IN_CLEAR);
    world_give_key(&world, "open", WORLD_KEY);
    forebay_connector_models_answer answer = SPISOR_INIT(forebay_connector_models_answer);
    CHECK(world.definition->models(world.definition->context, &answer, NULL) == SPISOR_OK);
    CHECK(answer.model_count == 3);
    world.definition->release_models_answer(world.definition->context, &answer);
    CHECK(strstr(world.log, "warn custom-connector warns of the provider open: " FAKE_CLEAR_NOTE) != NULL);
    CHECK(strstr(world.log, "provider ant") == NULL);
    expect_served(&world, "open/small", OPENAI_WHOLE);
    CHECK(strcmp(world.http.url, "POST http://192.168.0.2:8080/v1/chat/completions") == 0);
    world_close(&world);
}

/** A provider nobody can tell of is never taken for a safe one. */
static void refuses_the_models_when_the_host_cannot_tell_what_travels_in_clear(void) {
    connector_world world;
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    world_open(&world);
    world.http.refuse_clear_note = 1;
    forebay_connector_models_answer answer = SPISOR_INIT(forebay_connector_models_answer);
    CHECK(world.definition->models(world.definition->context, &answer, &refusal) == SPISOR_REFUSED);
    CHECK(answer.storage == NULL && refusal.detail != NULL && strstr(refusal.detail, "in clear") != NULL);
    world.definition->release_refusal(world.definition->context, &refusal);
    world_close(&world);
}

/** A number out of its range costs that number alone: the default stands in, and the log says so. */
static void takes_the_default_for_a_bad_number(const char *settings, const char *part) {
    connector_world world;
    world_open(&world);
    world_set(&world, settings);
    forebay_connector_models_answer answer = SPISOR_INIT(forebay_connector_models_answer);
    CHECK(world.definition->models(world.definition->context, &answer, NULL) == SPISOR_OK);
    CHECK(answer.model_count == 3);
    world.definition->release_models_answer(world.definition->context, &answer);
    if (strstr(world.log, part) == NULL) {
        check_fail(settings, "logged %s", world.log);
    }
    expect_served(&world, "open/small", OPENAI_WHOLE);
    CHECK(world.http.idle_milliseconds == 600000 && world.http.deadline_milliseconds == 3600000);
    world_close(&world);
}

static void a_request_ends_after_request_seconds(void) {
    connector_world world;
    world_open(&world);
    world_set(&world, "{\"request_seconds\": 90, \"idle_seconds\": 86400}");
    expect_served(&world, "open/small", OPENAI_WHOLE);
    CHECK(world.http.deadline_milliseconds == 90000 && world.http.idle_milliseconds == 86400000);
    CHECK(world.log[0] == '\0');
    world_close(&world);
}

static void names_a_setting_it_cannot_read(const char *settings, const char *part) {
    connector_world world;
    world_open(&world);
    world_set(&world, settings);
    forebay_connector_models_answer answer = SPISOR_INIT(forebay_connector_models_answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    CHECK(world.definition->models(world.definition->context, &answer, &refusal) == SPISOR_REFUSED);
    if (refusal.detail == NULL || strstr(refusal.detail, part) == NULL) {
        check_fail(settings, "refused with %s", refusal.detail == NULL ? "nothing" : refusal.detail);
    }
    world.definition->release_refusal(world.definition->context, &refusal);
    forebay_connector_handle_answer thrown;
    CHECK(world_handle(&world, "open/small", 0, 1, &thrown) == SPISOR_OK);
    CHECK(thrown.kind == FOREBAY_CONNECTOR_HANDLE_THROWN && strstr(thrown.message, part) != NULL);
    CHECK(world.http.opened == 0);
    world_release(&world, &thrown);
    world_close(&world);
}

/** A whole reply of one provider: the model asked for, what its upstream answers, and what it must be sent. */
typedef struct whole_reply {
    const char *model;
    const char *body;
    const char *route_key;
    const char *served_model;
    const char *url;
    const char *secret;
} whole_reply;

static void answers_a_whole_reply(const whole_reply *reply) {
    connector_world world;
    forebay_connector_handle_answer answer;
    const char *chunks[] = {reply->body};
    world_open(&world);
    world_script(&world, 200, chunks, 1);
    CHECK(world_handle(&world, reply->model, 0, 1, &answer) == SPISOR_OK);
    expect_text_response(&answer, reply->served_model);
    CHECK(world.http.live_responses == 0 && world.http.live_bodies == 0 && world.http.idle_milliseconds == 600000);
    CHECK(strcmp(world.http.route_key, reply->route_key) == 0);
    world_release(&world, &answer);
    expect_sent(&world, reply->url, reply->secret);
    world_close(&world);
}

static void answers_a_whole_reply_in_each_format(void) {
    static const whole_reply REPLIES[] = {
        {"open/small", OPENAI_WHOLE, "open", "small-1", "POST https://open.example/v1/chat/completions",
         "Authorization: Bearer " WORLD_KEY},
        {"gem/flash", GEMINI_WHOLE, "gem", "flash-1", "POST https://gem.example/v1beta/models/flash:generateContent",
         "x-goog-api-key: " WORLD_KEY},
        {"ant/opus", ANTHROPIC_WHOLE, "ant", "opus-1", "POST https://ant.example/v1/messages",
         "x-api-key: " WORLD_KEY},
    };
    for (size_t index = 0; index < sizeof REPLIES / sizeof REPLIES[0]; index++) {
        answers_a_whole_reply(&REPLIES[index]);
    }
}

/** Providers of each format that state how much their models write. */
#define LIMITED                                                                                                     \
    "{\"providers\": ["                                                                                             \
    "{\"id\": \"open\", \"baseUrl\": \"https://open.example/v1\", \"format\": \"openai\", "                         \
    "\"models\": [\"free\", {\"id\": \"small\", \"output\": 16384}, {\"id\": \"large\", \"output\": 20000}]}, "       \
    "{\"id\": \"old\", \"baseUrl\": \"https://old.example/v1\", \"format\": \"openai\", \"dialect\": \"older\", "    \
    "\"output\": 4096, \"models\": [\"small\"]}, "                                                                 \
    "{\"id\": \"gem\", \"baseUrl\": \"https://gem.example/v1beta\", \"format\": \"gemini\", \"output\": 8192, "      \
    "\"models\": [\"flash\"]}, "                                                                                   \
    "{\"id\": \"ant\", \"baseUrl\": \"https://ant.example/v1\", \"format\": \"anthropic\", "                       \
    "\"models\": [{\"id\": \"opus\", \"output\": 16384}, {\"id\": \"tiny\", \"output\": 1000}]}]}"

/** A request over LIMITED: its maximum and thinking budget, 0 for none, and what its body then holds or lacks. */
typedef struct limited_case {
    const char *model;
    uint64_t maximum;
    uint64_t budget;
    const char *part;
    const char *other_part;
    const char *missing;
} limited_case;

static const limited_case LIMITED_CASES[] = {
    {"open/small", 32000, 0, "\"max_completion_tokens\":16384", NULL, "32000"},
    {"open/small", 64, 0, "\"max_completion_tokens\":64", NULL, NULL},
    {"open/small", 0, 0, "\"max_completion_tokens\":16384", NULL, NULL},
    {"open/free", 32000, 0, "\"max_completion_tokens\":32000", NULL, NULL},
    {"open/free", 0, 0, "\"model\":\"free\"", NULL, "max_completion_tokens"},
    {"old/small", 32000, 0, "\"max_tokens\":4096", NULL, "32000"},
    {"gem/flash", 32000, 0, "\"maxOutputTokens\":8192", NULL, "32000"},
    {"gem/not-listed", 32000, 0, "\"maxOutputTokens\":8192", NULL, "32000"},
    {"gem/flash", 32000, 16000, "\"maxOutputTokens\":8192", "\"thinkingBudget\":4096", NULL},
    {"ant/opus", 0, 0, "\"max_tokens\":16384", NULL, NULL},
    {"ant/opus", 32000, 31999, "\"max_tokens\":16384", "\"budget_tokens\":16383", NULL},
    {"ant/opus", 32000, 8000, "\"max_tokens\":16384", "\"budget_tokens\":4096", NULL},
    {"ant/opus", 20000, 1024, "\"max_tokens\":16384", "\"budget_tokens\":1024", NULL},
    {"ant/opus", 16000, 15000, "\"max_tokens\":16000", "\"budget_tokens\":15000", NULL},
    {"ant/opus", 0, 1024, "\"max_tokens\":16384", "\"budget_tokens\":1024", NULL},
    {"ant/opus", 0, 20000, "\"max_tokens\":16384", "\"budget_tokens\":13598", NULL},
    {"ant/tiny", 32000, 10000, "\"max_tokens\":1000", NULL, "thinking"},
};

static void handle_limited(connector_world *world, const limited_case *limited) {
    asked_request asked;
    forebay_ir_thinking thinking = {sizeof thinking, 1, 1, limited->budget};
    ask_for(&asked, limited->model, 0);
    asked.request.has_max_tokens = limited->maximum != 0;
    asked.request.max_tokens = limited->maximum;
    asked.request.thinking = limited->budget == 0 ? NULL : &thinking;
    forebay_connector_handle_argument argument = SPISOR_INIT(forebay_connector_handle_argument);
    forebay_connector_handle_answer answer = SPISOR_INIT(forebay_connector_handle_answer);
    argument.request = &asked.request;
    CHECK(world->definition->handle(world->definition->context, &argument, &answer, NULL) == SPISOR_OK);
    CHECK(asked.request.max_tokens == limited->maximum && thinking.budget_tokens == limited->budget);
    world_release(world, &answer);
}

static void asks_no_model_for_more_than_its_stated_output(void) {
    connector_world world;
    world_open(&world);
    world_set(&world, LIMITED);
    world_give_key(&world, "old", WORLD_KEY);
    world_script(&world, 500, NULL, 0);
    for (size_t index = 0; index < sizeof LIMITED_CASES / sizeof LIMITED_CASES[0]; index++) {
        const limited_case *limited = &LIMITED_CASES[index];
        handle_limited(&world, limited);
        const char *body = world.http.body;
        if (strstr(body, limited->part) == NULL ||
            (limited->other_part != NULL && strstr(body, limited->other_part) == NULL) ||
            (limited->missing != NULL && strstr(body, limited->missing) != NULL)) {
            check_fail(limited->model, "case %u sent %s, expected %s", (unsigned)index, body, limited->part);
        }
    }
    world_close(&world);
}

static int times_in(const char *text, const char *part) {
    int times = 0;
    for (const char *at = strstr(text, part); at != NULL; at = strstr(at + 1, part)) {
        times++;
    }
    return times;
}

static void logs_once_a_model_that_an_application_asked_for_more(void) {
    static const limited_case ASKED[] = {{"open/small", 64, 0, NULL, NULL, NULL},
                                         {"open/small", 0, 0, NULL, NULL, NULL},
                                         {"open/small", 32000, 0, NULL, NULL, NULL},
                                         {"open/small", 64000, 0, NULL, NULL, NULL},
                                         {"open/large", 32000, 0, NULL, NULL, NULL}};
    connector_world world;
    world_open(&world);
    world_set(&world, LIMITED);
    world_script(&world, 500, NULL, 0);
    handle_limited(&world, &ASKED[0]);
    handle_limited(&world, &ASKED[1]);
    CHECK(world.log[0] == '\0');
    for (size_t index = 2; index < sizeof ASKED / sizeof ASKED[0]; index++) {
        handle_limited(&world, &ASKED[index]);
    }
    CHECK(times_in(world.log, "info custom-connector asks open/small for at most 16384 tokens, its stated output, "
                              "where an application asked for 32000") == 1);
    CHECK(times_in(world.log, "for at most ") == 2 && strstr(world.log, "open/large for at most 20000") != NULL);
    world_close(&world);
}

/** Asks `model` for a stream when `stream` is 1, with a maximum when `has_maximum` is, and expects `part` in the body. */
static void expect_sent_body(const char *settings, const char *model, uint32_t stream, uint32_t has_maximum,
                             const char *part, const char *missing) {
    connector_world world;
    asked_request asked;
    world_open(&world);
    world_set(&world, settings);
    world_script(&world, 500, NULL, 0);
    ask_for(&asked, model, stream);
    asked.request.has_max_tokens = has_maximum;
    forebay_connector_handle_argument argument = SPISOR_INIT(forebay_connector_handle_argument);
    forebay_connector_handle_answer answer = SPISOR_INIT(forebay_connector_handle_answer);
    argument.request = &asked.request;
    CHECK(world.definition->handle(world.definition->context, &argument, &answer, NULL) == SPISOR_OK);
    if (strstr(world.http.body, part) == NULL || (missing != NULL && strstr(world.http.body, missing) != NULL)) {
        check_fail(model, "sent %s, expected %s", world.http.body, part);
    }
    world_release(&world, &answer);
    world_close(&world);
}

#define OLDER_OPEN                                                                                                  \
    "{\"providers\": [{\"id\": \"open\", \"baseUrl\": \"https://open.example/v1\", \"format\": \"openai\", "         \
    "\"dialect\": \"older\", \"models\": [\"small\"]}]}"

/** What forebay-library's formats write as of their own commits, which the pin must hold. */
static void sends_what_current_models_take(void) {
    expect_sent_body("{}", "open/small", 1, 1, "\"max_completion_tokens\":64", "\"max_tokens\"");
    expect_sent_body("{}", "open/small", 1, 1, "\"stream_options\":{\"include_usage\":true}", NULL);
    expect_sent_body("{}", "ant/opus", 0, 0, "\"max_tokens\":32000", NULL);
    expect_sent_body("{}", "gem/flash", 0, 1, "\"maxOutputTokens\":64", "\"model\":\"flash\"");
}

static void sends_an_older_server_the_older_members(void) {
    expect_sent_body(OLDER_OPEN, "open/small", 1, 1, "\"max_tokens\":64", "\"max_completion_tokens\"");
    expect_sent_body(OLDER_OPEN, "open/small", 1, 1, "\"stream\":true", "stream_options");
}

static void refuses_and_sends_nothing(const char *model, int status, const char *reply_kind, const char *part) {
    connector_world world;
    forebay_connector_handle_answer answer;
    world_open(&world);
    CHECK(world_handle(&world, model, 0, 1, &answer) == SPISOR_OK);
    expect_own_failure(&answer, status, reply_kind, part);
    CHECK(answer.failure == NULL || answer.failure->has_retry_after == 0);
    CHECK(world.http.opened == 0);
    world_release(&world, &answer);
    world_close(&world);
}

static void answers_400_when_the_format_cannot_hold_the_request(void) {
    connector_world world;
    asked_request asked;
    world_open(&world);
    ask_for(&asked, "ant/opus", 0);
    asked.message.role = NULL;
    forebay_connector_handle_argument argument = SPISOR_INIT(forebay_connector_handle_argument);
    forebay_connector_handle_answer answer = SPISOR_INIT(forebay_connector_handle_answer);
    argument.request = &asked.request;
    CHECK(world.definition->handle(world.definition->context, &argument, &answer, NULL) == SPISOR_OK);
    expect_own_failure(&answer, 400, "FOREBAY_REPLY_INVALID_REQUEST", "role");
    CHECK(world.http.opened == 0);
    world_release(&world, &answer);
    world_close(&world);
}

static void answers_401_naming_the_action_without_a_usable_key(const char *key) {
    connector_world world;
    forebay_connector_handle_answer answer;
    world_open(&world);
    CHECK(world_remove_secret(&world, "provider.open.key.1", NULL) == WEIVEL_STATUS_OK);
    if (key != NULL) {
        world_give_key(&world, "open", key);
    }
    CHECK(world_handle(&world, "open/small", 0, 1, &answer) == SPISOR_OK);
    expect_own_failure(&answer, 401, "FOREBAY_REPLY_API_ERROR", "set-key action");
    CHECK(world.http.opened == 0);
    world_release(&world, &answer);
    world_close(&world);
}

static void throws_when_the_secrets_or_the_accounts_refuse(void) {
    connector_world world;
    forebay_connector_handle_answer answer;
    world_open(&world);
    world.refuse_secrets = "the secrets file is locked";
    CHECK(world_handle(&world, "open/small", 0, 1, &answer) == SPISOR_OK);
    expect_thrown(&answer, "custom-connector could not serve the request: the secrets file is locked");
    world_release(&world, &answer);
    world.refuse_secrets = NULL;
    world_write(world.accounts_folder, "a file where the folder goes");
    CHECK(world_handle(&world, "open/small", 0, 1, &answer) == SPISOR_OK);
    expect_thrown(&answer, "custom-connector could not serve the request: the plugin's folder for its accounts cannot "
                           "be made");
    CHECK(world.http.opened == 0);
    world_release(&world, &answer);
    world_close(&world);
}

static void throws_what_http_refuses_with(void) {
    connector_world world;
    forebay_connector_handle_answer answer;
    world_open(&world);
    world_script(&world, 200, NULL, 0);
    world.http.script.refuse_open = "custom-connector may not reach https://open.example:443";
    CHECK(world_handle(&world, "open/small", 0, 1, &answer) == SPISOR_OK);
    expect_thrown(&answer,
                  "custom-connector could not serve the request: custom-connector may not reach https://open.example:443");
    world_release(&world, &answer);
    world_close(&world);
}

static void throws_a_whole_answer_that_breaks_off(void) {
    connector_world world;
    forebay_connector_handle_answer answer;
    const char *chunks[] = {"{\"id\":"};
    world_open(&world);
    world_script(&world, 200, chunks, 1);
    world.http.script.refuse_read = "the transfer ended short";
    CHECK(world_handle(&world, "open/small", 0, 1, &answer) == SPISOR_OK);
    expect_thrown(&answer, "custom-connector could not serve the request: the transfer ended short");
    world_release(&world, &answer);
    world_close(&world);
}

static void answers_502_for_an_answer_it_cannot_use(const char *settings, const char *body, const char *part) {
    connector_world world;
    forebay_connector_handle_answer answer;
    const char *chunks[] = {body};
    world_open(&world);
    world_set(&world, settings);
    world_script(&world, 200, chunks, 1);
    CHECK(world_handle(&world, "open/small", 0, 1, &answer) == SPISOR_OK);
    expect_own_failure(&answer, 502, "FOREBAY_REPLY_PROVIDER_FAILURE", part);
    world_release(&world, &answer);
    world_close(&world);
}

static void a_429_is_handed_on_and_cools_the_provider_until_its_reset(void) {
    connector_world world;
    forebay_connector_handle_answer answer;
    const char *chunks[] = {"{\"error\":", "\"slow down\"}"};
    double began = world_clock;
    world_open(&world);
    world_script(&world, 429, chunks, 2);
    world.http.script.header_names[0] = "retry-after";
    world.http.script.header_values[0] = "30";
    world.http.script.header_names[1] = "content-type";
    world.http.script.header_values[1] = "application/json";
    CHECK(world_handle(&world, "open/small", 0, 1, &answer) == SPISOR_OK);
    CHECK(answer.kind == FOREBAY_CONNECTOR_HANDLE_FAILURE && answer.failure->status == 429);
    CHECK(strcmp(answer.failure->body, "{\"error\":\"slow down\"}") == 0 && answer.failure->header_count == 2);
    CHECK(strcmp(header_of(answer.failure, "retry-after"), "30") == 0);
    expect_wait(&answer, 30000);
    world_release(&world, &answer);
    world_clock += 10000;
    expect_cooling(&world, "open/small", 20000);
    expect_served(&world, "ant/opus", ANTHROPIC_WHOLE);
    world_clock += 20000;
    expect_served(&world, "open/small", OPENAI_WHOLE);
    world_clock = began;
    world_close(&world);
}

static void a_429_without_a_reset_cools_the_provider_for_a_while(void) {
    connector_world world;
    forebay_connector_handle_answer answer;
    world_open(&world);
    world_script(&world, 429, NULL, 0);
    CHECK(world_handle(&world, "open/small", 1, 1, &answer) == SPISOR_OK);
    CHECK(answer.kind == FOREBAY_CONNECTOR_HANDLE_FAILURE && answer.failure->has_retry_after == 0);
    CHECK(answer.failure != NULL && strcmp(answer.failure->body, "") == 0);
    world_release(&world, &answer);
    expect_cooling(&world, "open/small", 7500);
    world_close(&world);
}

static void a_refused_key_is_handed_on_with_the_key_hidden(void) {
    connector_world world;
    forebay_connector_handle_answer answer;
    const char *chunks[] = {"no such key: " WORLD_KEY "\xff."};
    world_open(&world);
    world_script(&world, 401, chunks, 1);
    CHECK(world_handle(&world, "open/small", 0, 1, &answer) == SPISOR_OK);
    CHECK(answer.kind == FOREBAY_CONNECTOR_HANDLE_FAILURE && answer.failure->status == 401);
    CHECK(answer.failure != NULL && strcmp(answer.failure->body, "no such key: *****************?.") == 0);
    world_release(&world, &answer);
    world_close(&world);
}

static void another_failure_is_handed_on_whole_or_not_and_cools_nothing(void) {
    connector_world world;
    forebay_connector_handle_answer answer;
    const char *chunks[] = {"overloaded"};
    world_open(&world);
    world_script(&world, 529, chunks, 1);
    world.http.script.refuse_read = "the transfer ended short";
    CHECK(world_handle(&world, "open/small", 0, 1, &answer) == SPISOR_OK);
    CHECK(answer.kind == FOREBAY_CONNECTOR_HANDLE_FAILURE && answer.failure->status == 529);
    CHECK(answer.failure != NULL && strcmp(answer.failure->body, "overloaded") == 0);
    world_release(&world, &answer);
    expect_served(&world, "open/small", OPENAI_WHOLE);
    world_close(&world);
}

static void a_failure_s_body_is_cut_at_the_limit(void) {
    connector_world world;
    forebay_connector_handle_answer answer;
    const char *chunks[] = {"12345", "67890"};
    world_open(&world);
    world_set(&world, "{\"body_limit_bytes\": 7}");
    world_script(&world, 500, chunks, 2);
    CHECK(world_handle(&world, "open/small", 0, 1, &answer) == SPISOR_OK);
    CHECK(answer.failure != NULL && strcmp(answer.failure->body, "1234567") == 0);
    world_release(&world, &answer);
    world_close(&world);
}

static void a_paused_provider_answers_503_and_no_store_holds_the_key(void) {
    connector_world world;
    forebay_connector_handle_answer answer;
    char path[WORLD_PATH_BYTES + 64];
    world_open(&world);
    expect_served(&world, "open/small", OPENAI_WHOLE);
    snprintf(path, sizeof path, "%s/provider.open.json", world.accounts_folder);
    char *store = check_read_text(path);
    CHECK(store != NULL && strstr(store, WORLD_KEY) == NULL);
    free(store);
    snprintf(path, sizeof path, "%s/paused.json", world.accounts_folder);
    world_write(path, "{\"accounts\": [{\"id\": \"open\"}]}");
    CHECK(world_handle(&world, "open/small", 0, 1, &answer) == SPISOR_OK);
    expect_own_failure(&answer, 503, "FOREBAY_REPLY_PROVIDER_FAILURE", "is paused");
    world_release(&world, &answer);
    world_close(&world);
}

static void refuses_an_argument_or_an_answer_it_cannot_read(void) {
    connector_world world;
    asked_request asked;
    world_open(&world);
    ask_for(&asked, "open/small", 0);
    const forebay_connector_definition *definition = world.definition;
    forebay_connector_handle_argument argument = SPISOR_INIT(forebay_connector_handle_argument);
    forebay_connector_handle_answer answer = SPISOR_INIT(forebay_connector_handle_answer);
    forebay_connector_cancel_argument cancel = SPISOR_INIT(forebay_connector_cancel_argument);
    CHECK(definition->handle(definition->context, NULL, &answer, NULL) == SPISOR_MALFORMED);
    CHECK(definition->handle(definition->context, &argument, &answer, NULL) == SPISOR_MALFORMED);
    argument.request = &asked.request;
    argument.header_count = 1;
    CHECK(definition->handle(definition->context, &argument, &answer, NULL) == SPISOR_MALFORMED);
    argument.header_count = 0;
    argument.size = 8;
    CHECK(definition->handle(definition->context, &argument, &answer, NULL) == SPISOR_MALFORMED);
    CHECK(definition->models(definition->context, NULL, NULL) == SPISOR_MALFORMED);
    CHECK(definition->next(definition->context, NULL, NULL, NULL) == SPISOR_MALFORMED);
    CHECK(definition->cancel(definition->context, NULL, NULL) == SPISOR_MALFORMED);
    cancel.size = 4;
    CHECK(definition->cancel(definition->context, &cancel, NULL) == SPISOR_MALFORMED);
    CHECK(world.http.opened == 0);
    world_close(&world);
}

static void answers_what_it_cannot_serve(void) {
    refuses_and_sends_nothing("small", 400, "FOREBAY_REPLY_INVALID_REQUEST", "model must be <provider>/<model>, got: small");
    refuses_and_sends_nothing("ghost/small", 410, "FOREBAY_REPLY_API_ERROR", "unknown provider ghost");
    refuses_and_sends_nothing("broken/m", 410, "FOREBAY_REPLY_API_ERROR", "cannot be used: at least one model id");
    answers_400_when_the_format_cannot_hold_the_request();
    answers_401_naming_the_action_without_a_usable_key(NULL);
    answers_401_naming_the_action_without_a_usable_key("two words");
    throws_when_the_secrets_or_the_accounts_refuse();
    throws_what_http_refuses_with();
    throws_a_whole_answer_that_breaks_off();
    answers_502_for_an_answer_it_cannot_use("{}", "<html>", "the answer of provider open is not in its format");
    answers_502_for_an_answer_it_cannot_use("{\"body_limit_bytes\": 16}", OPENAI_WHOLE,
                                            "is longer than the body_limit_bytes setting");
}

int main(void) {
    spisor_json_use_library_allocator();
    has_every_operation_of_the_contract();
    offers_the_usable_providers_models_and_logs_the_skipped_one();
    logs_nothing_as_it_was_typed_into_the_setting(
        "{\"id\": \"typed\\nkey\", \"format\": \"typed\"}", "the provider number 1 of the providers setting: ");
    logs_nothing_as_it_was_typed_into_the_setting(
        "{\"id\": \"a\", \"baseUrl\": \"https://a.example\", \"format\": \"typed\", \"models\": [\"m\"]}",
        "the provider a: format is none of openai");
    logs_nothing_as_it_was_typed_into_the_setting(
        "{\"id\": \"a\", \"baseUrl\": \"https://a.example\", \"format\": \"openai\", \"models\": [\"m\"], \"typed\": 1}",
        "the provider a: member number 5 is none of a provider's");
    warns_of_an_provider_once_until_the_setting_changes();
    asks_for_the_headers_its_providers_take_from_the_client();
    a_line_holds_a_name_plain_and_cut();
    serves_a_private_address_over_plain_http_and_logs_who_can_read_it();
    refuses_the_models_when_the_host_cannot_tell_what_travels_in_clear();
    names_a_setting_it_cannot_read("{\"providers\": {}}", "the providers setting");
    takes_the_default_for_a_bad_number("{\"idle_seconds\": 0}", "warn the idle_seconds setting of custom-connector must "
                                                                 "be a number from 1 to 86400, so its default 600 "
                                                                 "stands in");
    takes_the_default_for_a_bad_number("{\"body_limit_bytes\": \"9\"}", "from 1 to 1073741824, so its default 33554432 ");
    takes_the_default_for_a_bad_number("{\"request_seconds\": 86401}", "from 1 to 86400, so its default 3600 ");
    a_request_ends_after_request_seconds();
    sends_what_current_models_take();
    sends_an_older_server_the_older_members();
    asks_no_model_for_more_than_its_stated_output();
    logs_once_a_model_that_an_application_asked_for_more();
    answers_a_whole_reply_in_each_format();
    answers_what_it_cannot_serve();
    a_429_is_handed_on_and_cools_the_provider_until_its_reset();
    a_429_without_a_reset_cools_the_provider_for_a_while();
    a_refused_key_is_handed_on_with_the_key_hidden();
    another_failure_is_handed_on_whole_or_not_and_cools_nothing();
    a_failure_s_body_is_cut_at_the_limit();
    a_paused_provider_answers_503_and_no_store_holds_the_key();
    refuses_an_argument_or_an_answer_it_cannot_read();
    return check_summary("provider_test");
}
