/**
 * @file
 * A provider of the openai-responses format, and an effort in each format: what is sent, whose thinking goes back to
 * whom, what happens when the provider refuses it, and what the log says was left out.
 */

#include "connector_call.h"
#include "answers.h"
#include "spisor/definition.h"

#define SETTINGS                                                                                                    \
    "{\"providers\": ["                                                                                             \
    "{\"id\": \"res\", \"baseUrl\": \"https://res.example/v1\", \"format\": \"openai-responses\", "                 \
    "\"efforts\": [\"low\", \"high\"], \"models\": [\"large\", \"other\", {\"id\": \"bare\", \"efforts\": []}]}, " \
    "{\"id\": \"open\", \"baseUrl\": \"https://open.example/v1\", \"format\": \"openai\", "                         \
    "\"models\": [\"small\", {\"id\": \"deep\", \"efforts\": [\"none\", \"low\", \"medium\"]}]}, "                  \
    "{\"id\": \"gem\", \"baseUrl\": \"https://gem.example/v1beta\", \"format\": \"gemini\", "                       \
    "\"efforts\": [\"low\", \"high\"], \"models\": [\"flash\"]}, "                                                  \
    "{\"id\": \"ant\", \"baseUrl\": \"https://ant.example/v1\", \"format\": \"anthropic\", \"models\": [\"opus\"]}]}"

#define ITEM "{\"type\":\"reasoning\",\"id\":\"rs_1\",\"summary\":[],\"encrypted_content\":\"SEALED\"}"
#define NOTE_OF(origin, item) "$responses:{\"origin\":\"" origin "\",\"item\":" item "}"
#define NOTE(origin) NOTE_OF(origin " at https://res.example", ITEM)
#define NEW_ITEM "{\"type\":\"reasoning\",\"id\":\"rs_2\",\"summary\":[],\"encrypted_content\":\"FRESH\"}"
#define ANSWER_WITH_THINKING                                                                                        \
    "{\"id\":\"r\",\"status\":\"completed\",\"model\":\"l\",\"output\":[" ITEM                                      \
    ",{\"id\":\"m\",\"type\":\"message\",\"content\":[{\"type\":\"output_text\",\"text\":\"Hi\"}]}]}"
#define REFUSED_THINKING                                                                                            \
    "{\"error\":{\"message\":\"The encrypted content rs_1 could not be verified.\",\"type\":\"invalid_request_error\"," \
    "\"param\":null,\"code\":\"invalid_encrypted_content\"}}"
#define ANOTHER_REFUSAL "{\"error\":{\"message\":\"Unknown parameter\",\"type\":\"invalid_request_error\"}}"

static void open_world(connector_world *world) {
    world_open(world);
    world_set(world, SETTINGS);
    world_give_key(world, "res", WORLD_KEY);
}

/** A conversation of a question, an answer that was thought about under `signature`, and another question. */
typedef struct conversation {
    forebay_ir_request request;
    forebay_ir_message messages[3];
    forebay_ir_block question;
    forebay_ir_block answer[2];
} conversation;

static void begin_conversation(conversation *held, const char *model, const char *signature) {
    static const char *const ROLES[] = {"user", "assistant", "user"};
    memset(held, 0, sizeof *held);
    held->question.kind = FOREBAY_IR_BLOCK_TEXT;
    held->question.text = "Hello?";
    held->answer[0].kind = FOREBAY_IR_BLOCK_THINKING;
    held->answer[0].text = "";
    held->answer[0].signature = signature;
    held->answer[1].kind = FOREBAY_IR_BLOCK_TEXT;
    held->answer[1].text = "Hi";
    for (size_t index = 0; index < 3; index++) {
        held->messages[index].role = ROLES[index];
        held->messages[index].content = index == 1 ? held->answer : &held->question;
        held->messages[index].content_count = index == 1 ? 2 : 1;
    }
    held->request.size = (uint32_t)sizeof held->request;
    held->request.model = model;
    held->request.messages = held->messages;
    held->request.message_count = 3;
}

static void handle(connector_world *world, const forebay_ir_request *request, forebay_connector_handle_answer *answer) {
    forebay_connector_handle_argument argument = SPISOR_INIT(forebay_connector_handle_argument);
    forebay_connector_handle_answer empty = SPISOR_INIT(forebay_connector_handle_answer);
    *answer = empty;
    argument.request = request;
    CHECK(world->definition->handle(world->definition->context, &argument, answer, NULL) == SPISOR_OK);
}

static void ask(connector_world *world, const forebay_ir_request *request) {
    forebay_connector_handle_answer answer;
    handle(world, request, &answer);
    world_release(world, &answer);
}

static int times_in(const char *text, const char *part) {
    int times = 0;
    for (const char *at = strstr(text, part); at != NULL; at = strstr(at + 1, part)) {
        times++;
    }
    return times;
}

static void expect_body(const connector_world *world, const char *label, const char *part, int is_there) {
    if ((strstr(world->http.body, part) != NULL) != is_there) {
        check_fail(label, "sent %s, %s %s", world->http.body, is_there ? "without" : "with", part);
    }
}

static void is_asked_by_its_own_path_and_stores_nothing(void) {
    connector_world world;
    forebay_connector_handle_answer answer;
    const char *chunks[] = {RESPONSES_WHOLE};
    open_world(&world);
    world_script(&world, 200, chunks, 1);
    CHECK(world_handle(&world, "res/large", 0, 1, &answer) == SPISOR_OK);
    CHECK(answer.kind == FOREBAY_CONNECTOR_HANDLE_RESPONSE && strcmp(answer.response->content[0].text, "Hi there") == 0);
    CHECK(strcmp(world.http.url, "POST https://res.example/v1/responses") == 0);
    CHECK(strcmp(world.http.secret_line, "Authorization: Bearer " WORLD_KEY) == 0);
    expect_body(&world, "a request", "\"store\":false", 1);
    expect_body(&world, "a request", WORLD_KEY, 0);
    world_release(&world, &answer);
    world_close(&world);
}

static void its_thinking_names_the_account_and_the_model_and_no_key(void) {
    connector_world world;
    forebay_connector_handle_answer answer;
    const char *chunks[] = {ANSWER_WITH_THINKING};
    open_world(&world);
    world_script(&world, 200, chunks, 1);
    CHECK(world_handle(&world, "res/large", 0, 1, &answer) == SPISOR_OK);
    const char *signature = answer.kind == FOREBAY_CONNECTOR_HANDLE_RESPONSE ? answer.response->content[0].signature : NULL;
    if (signature == NULL || strcmp(signature, NOTE("res/1/large")) != 0) {
        check_fail("a signature", "is %s", signature == NULL ? "(none)" : signature);
    }
    world_release(&world, &answer);
    world_close(&world);
}

static void a_stream_s_thinking_names_them_too(void) {
    connector_world world;
    const char *chunks[] = {"event: response.output_item.done\ndata: {\"type\":\"response.output_item.done\","
                            "\"output_index\":0,\"item\":" ITEM "}\n\n",
                            "data: {\"type\":\"response.completed\",\"response\":{\"status\":\"completed\"}}\n\n"};
    int signatures = 0;
    open_world(&world);
    world_script(&world, 200, chunks, 2);
    forebay_connector_stream *stream = open_stream(&world, "res/large", 1);
    for (uint32_t kind = FOREBAY_CONNECTOR_NEXT_EVENT; kind == FOREBAY_CONNECTOR_NEXT_EVENT;) {
        forebay_connector_next_answer next = SPISOR_INIT(forebay_connector_next_answer);
        CHECK(connector_next(world.definition, stream, &next) == SPISOR_OK);
        kind = next.kind;
        if (kind == FOREBAY_CONNECTOR_NEXT_EVENT && next.event->kind == FOREBAY_IR_EVENT_THINKING_SIGNATURE) {
            signatures += strcmp(next.event->signature, NOTE("res/1/large")) == 0;
        }
    }
    CHECK(signatures == 1);
    end_stream(&world, stream);
    world_close(&world);
}

static void thinking_goes_back_to_its_own_account_and_model_alone(void) {
    static const struct {
        const char *model;
        const char *signature;
        int is_sent;
    } CASES[] = {
        {"res/large", NOTE("res/1/large"), 1}, {"res/other", NOTE("res/1/large"), 0},
        {"res/large", NOTE("res/2/large"), 0}, {"res/large", NOTE("elsewhere/1/large"), 0},
        {"open/small", NOTE("res/1/large"), 0}, {"ant/opus", NOTE("res/1/large"), 0},
        {"gem/flash", NOTE("res/1/large"), 0},
    };
    for (size_t index = 0; index < sizeof CASES / sizeof CASES[0]; index++) {
        connector_world world;
        conversation held;
        open_world(&world);
        world_script(&world, 500, NULL, 0);
        begin_conversation(&held, CASES[index].model, CASES[index].signature);
        ask(&world, &held.request);
        expect_body(&world, CASES[index].model, "SEALED", CASES[index].is_sent);
        CHECK((strstr(world.log, "thinking of another model or account") == NULL) == CASES[index].is_sent);
        world_close(&world);
    }
}

/** Gives the provider a second account, its store made by the request before. */
static void add_second_account(connector_world *world) {
    static const char KEY[] = "https://res.example two-key";
    char store[WORLD_PATH_BYTES + 64];
    snprintf(store, sizeof store, "%s/provider.res.json", world->accounts_folder);
    world_write(store, "{\"accounts\": [{\"id\": \"1\"}, {\"id\": \"2\", \"rank\": 1}]}");
    CHECK(world_set_secret(world, "provider.res.key.2", (const uint8_t *)KEY, sizeof KEY - 1, NULL) ==
          WEIVEL_STATUS_OK);
}

/** As when the first account reached its limit: the second is asked the same request without the first one's thinking. */
static void the_next_account_is_not_sent_the_thinking_of_the_one_before(void) {
    connector_world world;
    conversation held;
    open_world(&world);
    world_script(&world, 500, NULL, 0);
    begin_conversation(&held, "res/large", NOTE("res/1/large"));
    ask(&world, &held.request);
    add_second_account(&world);
    forebay_connector_handle_argument argument = SPISOR_INIT(forebay_connector_handle_argument);
    argument.request = &held.request;
    argument.account = "2";
    for (int is_own = 0; is_own < 2; is_own++) {
        forebay_connector_handle_answer answer = SPISOR_INIT(forebay_connector_handle_answer);
        held.answer[0].signature = is_own ? NOTE("res/2/large") : NOTE("res/1/large");
        CHECK(world.definition->handle(world.definition->context, &argument, &answer, NULL) == SPISOR_OK);
        CHECK(strcmp(world.http.secret_line, "Authorization: Bearer two-key") == 0);
        expect_body(&world, "the second account", "SEALED", is_own);
        world_release(&world, &answer);
    }
    world_close(&world);
}

/** What the first of several requests held. */
typedef struct first_try {
    const connector_world *world;
    int has_thinking;
} first_try;

static void look_at_first_try(void *data) {
    first_try *first = data;
    first->has_thinking = strstr(first->world->http.body, "SEALED") != NULL;
}

static const char *const REFUSED_CHUNKS[] = {REFUSED_THINKING};
static const char *const OTHER_CHUNKS[] = {ANOTHER_REFUSAL};
static const char *const ANSWER_CHUNKS[] = {RESPONSES_WHOLE};

/** Refuses the thinking of the first request, and answers whatever comes after it. */
static void script_one_refusal(connector_world *world) {
    static const fake_script ANSWER = {.status = 200, .chunks = ANSWER_CHUNKS, .chunk_count = 1};
    world_script(world, 400, REFUSED_CHUNKS, 1);
    world->http.script.then = &ANSWER;
}

static void refused_thinking_is_left_out_of_one_more_try(void) {
    connector_world world;
    conversation held;
    forebay_connector_handle_answer answer;
    first_try first = {&world, 0};
    open_world(&world);
    begin_conversation(&held, "res/large", NOTE("res/1/large"));
    world_script(&world, 400, REFUSED_CHUNKS, 1);
    world.http.script.meanwhile = look_at_first_try;
    world.http.script.meanwhile_data = &first;
    handle(&world, &held.request, &answer);
    CHECK(first.has_thinking && world.http.opened == 2);
    expect_body(&world, "the second try", "SEALED", 0);
    expect_body(&world, "the second try", "\"content\":\"Hi\"", 1);
    CHECK(answer.kind == FOREBAY_CONNECTOR_HANDLE_FAILURE && answer.failure->status == 400);
    CHECK(strstr(world.log, "warn custom-connector asks res/large again without its earlier thinking, which the "
                            "provider could not read") != NULL);
    world_release(&world, &answer);
    world_close(&world);
}

/** The turns after a refusal are sent once: what was refused stays out, what the model thought since goes back. */
static void a_refusal_is_remembered_for_the_turns_after_it(void) {
    connector_world world;
    conversation held;
    forebay_ir_block later[2];
    forebay_ir_message messages[5];
    open_world(&world);
    begin_conversation(&held, "res/large", NOTE("res/1/large"));
    script_one_refusal(&world);
    ask(&world, &held.request);
    memcpy(messages, held.messages, sizeof held.messages);
    later[0] = held.answer[0];
    later[0].signature = NOTE_OF("res/1/large at https://res.example", NEW_ITEM);
    later[1] = held.answer[1];
    messages[3] = held.messages[1];
    messages[3].content = later;
    messages[4] = held.messages[2];
    held.request.messages = messages;
    held.request.message_count = 5;
    world_script(&world, 500, NULL, 0);
    int before = world.http.opened;
    ask(&world, &held.request);
    CHECK(world.http.opened == before + 1);
    expect_body(&world, "the turn after a refusal", "SEALED", 0);
    expect_body(&world, "the turn after a refusal", "FRESH", 1);
    CHECK(times_in(world.log, "again without its earlier thinking") == 1);
    world_close(&world);
}

/** A second try that is refused too shows that the thinking was not why, so the next turn gives it back. */
static void thinking_is_blamed_only_once_a_try_without_it_works(void) {
    connector_world world;
    conversation held;
    open_world(&world);
    begin_conversation(&held, "res/large", NOTE("res/1/large"));
    world_script(&world, 400, REFUSED_CHUNKS, 1);
    ask(&world, &held.request);
    CHECK(world.http.opened == 2);
    world_script(&world, 200, ANSWER_CHUNKS, 1);
    ask(&world, &held.request);
    expect_body(&world, "the turn after two refusals", "SEALED", 1);
    world_close(&world);
}

/** The same provider and account at another address is another reader. */
static void thinking_does_not_follow_the_provider_to_another_address(void) {
    connector_world world;
    conversation held;
    open_world(&world);
    world_set(&world, "{\"providers\": [{\"id\": \"res\", \"baseUrl\": \"https://moved.example/v1\", "
                      "\"format\": \"openai-responses\", \"models\": [\"large\"]}]}");
    CHECK(world_set_secret(&world, "provider.res.key.1", (const uint8_t *)"https://moved.example a-key", 27, NULL) ==
          WEIVEL_STATUS_OK);
    world_script(&world, 500, NULL, 0);
    begin_conversation(&held, "res/large", NOTE("res/1/large"));
    ask(&world, &held.request);
    CHECK(strstr(world.http.url, "https://moved.example/v1/responses") != NULL);
    expect_body(&world, "another address", "SEALED", 0);
    world_close(&world);
}

static void sampling_is_sent_where_the_setting_says_it_is_taken(void) {
    static const struct {
        const char *model;
        int is_sent;
    } CASES[] = {{"res/warm", 1}, {"res/cold", 0}};
    for (size_t index = 0; index < 2; index++) {
        connector_world world;
        conversation held;
        open_world(&world);
        world_set(&world, "{\"providers\": [{\"id\": \"res\", \"baseUrl\": \"https://res.example/v1\", "
                          "\"format\": \"openai-responses\", \"sampling\": true, "
                          "\"models\": [\"warm\", {\"id\": \"cold\", \"sampling\": false}]}]}");
        world_script(&world, 500, NULL, 0);
        begin_conversation(&held, CASES[index].model, NULL);
        held.answer[0] = held.answer[1];
        held.request.has_temperature = 1;
        held.request.temperature = 0;
        ask(&world, &held.request);
        expect_body(&world, CASES[index].model, "\"temperature\":0", CASES[index].is_sent);
        CHECK((strstr(world.log, "temperature for a model that may think") == NULL) == CASES[index].is_sent);
        world_close(&world);
    }
}

static void no_other_refusal_is_tried_again(void) {
    connector_world world;
    conversation held;
    open_world(&world);
    begin_conversation(&held, "res/large", NOTE("res/1/large"));
    world_script(&world, 400, OTHER_CHUNKS, 1);
    ask(&world, &held.request);
    CHECK(world.http.opened == 1);
    begin_conversation(&held, "res/large", NOTE("res/2/large"));
    world_script(&world, 400, REFUSED_CHUNKS, 1);
    ask(&world, &held.request);
    CHECK(world.http.opened == 2);
    world_close(&world);
}

/** An effort asked of a model, and what its body then holds and lacks, NULL for nothing. */
typedef struct effort_case {
    const char *model;
    const char *effort;
    const char *part;
    const char *missing;
} effort_case;

static const effort_case EFFORT_CASES[] = {
    {"res/large", "high", "\"reasoning\":{\"effort\":\"high\"}", NULL},
    {"res/large", "max", "\"reasoning\":{\"effort\":\"high\"}", NULL},
    {"res/large", "medium", "\"reasoning\":{\"effort\":\"low\"}", NULL},
    {"res/bare", "medium", NULL, "effort"},
    {"open/small", "medium", NULL, "effort"},
    {"open/deep", "xhigh", "\"reasoning_effort\":\"medium\"", NULL},
    {"gem/flash", "max", "\"thinkingLevel\":\"HIGH\"", NULL},
    {"ant/opus", "max", "\"output_config\":{\"effort\":\"max\"}", NULL},
};

static void ask_with_effort(connector_world *world, const char *model, const char *effort) {
    conversation held;
    begin_conversation(&held, model, NULL);
    held.answer[0] = held.answer[1];
    held.request.effort = effort;
    ask(world, &held.request);
}

static void an_effort_reaches_each_format_as_its_model_takes_it(void) {
    connector_world world;
    open_world(&world);
    world_script(&world, 500, NULL, 0);
    for (size_t index = 0; index < sizeof EFFORT_CASES / sizeof EFFORT_CASES[0]; index++) {
        const effort_case *asked = &EFFORT_CASES[index];
        ask_with_effort(&world, asked->model, asked->effort);
        if (asked->part != NULL) {
            expect_body(&world, asked->model, asked->part, 1);
        }
        if (asked->missing != NULL) {
            expect_body(&world, asked->model, asked->missing, 0);
        }
    }
    CHECK(times_in(world.log, "an effort") == 1);
    ask_with_effort(&world, "open/small", "low");
    CHECK(times_in(world.log, "info custom-connector does not send open/small an effort: name the ones it takes as "
                              "efforts in the providers setting") == 1);
    world_close(&world);
}

static void what_a_format_has_no_place_for_is_said_once_a_model(void) {
    connector_world world;
    conversation held;
    open_world(&world);
    world_script(&world, 500, NULL, 0);
    for (int time = 0; time < 2; time++) {
        begin_conversation(&held, "res/large", NULL);
        held.answer[0] = held.answer[1];
        held.request.has_top_k = 1;
        held.request.top_k = 5;
        ask(&world, &held.request);
    }
    CHECK(times_in(world.log, "info custom-connector asks res/large without what the openai-responses format has no "
                              "place for or cannot use: top_k") == 1);
    held.request.model = "ant/opus";
    ask(&world, &held.request);
    CHECK(times_in(world.log, "no place for") == 1);
    world_close(&world);
}

/** The request's first shape ends at `shows_thinking`, so a shorter one is of no version and nothing is asked. */
static void a_request_below_the_first_shape_is_refused(void) {
    connector_world world;
    conversation held;
    open_world(&world);
    begin_conversation(&held, "res/large", NULL);
    held.request.size = (uint32_t)SPISOR_SHAPE_THROUGH(forebay_ir_request, extensions);
    forebay_connector_handle_argument argument = SPISOR_INIT(forebay_connector_handle_argument);
    forebay_connector_handle_answer answer = SPISOR_INIT(forebay_connector_handle_answer);
    argument.request = &held.request;
    CHECK(world.definition->handle(world.definition->context, &argument, &answer, NULL) == SPISOR_MALFORMED);
    CHECK(world.http.opened == 0);
    world_close(&world);
}

int main(void) {
    spisor_json_use_library_allocator();
    is_asked_by_its_own_path_and_stores_nothing();
    its_thinking_names_the_account_and_the_model_and_no_key();
    a_stream_s_thinking_names_them_too();
    thinking_goes_back_to_its_own_account_and_model_alone();
    the_next_account_is_not_sent_the_thinking_of_the_one_before();
    refused_thinking_is_left_out_of_one_more_try();
    no_other_refusal_is_tried_again();
    a_refusal_is_remembered_for_the_turns_after_it();
    thinking_is_blamed_only_once_a_try_without_it_works();
    thinking_does_not_follow_the_provider_to_another_address();
    sampling_is_sent_where_the_setting_says_it_is_taken();
    an_effort_reaches_each_format_as_its_model_takes_it();
    what_a_format_has_no_place_for_is_said_once_a_model();
    a_request_below_the_first_shape_is_refused();
    return check_summary("responses_test");
}
