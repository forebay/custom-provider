/**
 * @file
 * Fails every allocation of the connector's operations and actions, one at a time and from that one on. Each failure
 * must answer OUT_OF_MEMORY with the answer empty, or the operation's own answer where it did not need the memory,
 * with every block released and nothing of http held.
 */

#include "answers.h"

#include "allocation.h"
#include "allocation_failure.h"
#include "plugin_keys.h"

#define MOST_ATTEMPTS 20000

/** One operation run with an allocation failing: what is run, and what it answers when it has the memory. */
typedef struct memory_case {
    const char *label;
    const char *model;
    uint32_t stream;
    int64_t status;
    const char *const *chunks;
    size_t chunk_count;
    uint32_t kind;
} memory_case;

static const char *const OPENAI_WHOLE_CHUNKS[] = {OPENAI_WHOLE};
static const char *const GEMINI_WHOLE_CHUNKS[] = {GEMINI_WHOLE};
static const char *const ANTHROPIC_WHOLE_CHUNKS[] = {ANTHROPIC_WHOLE};
static const char *const ANTHROPIC_TOOL_CHUNKS[] = {
    "{\"id\":\"r\",\"model\":\"o\",\"content\":[{\"type\":\"text\",\"text\":\"Hi there\"},{\"type\":\"tool_use\",\"id\":\"t\","
    "\"name\":\"look\",\"input\":{\"at\":[1,\"a\"]}}],\"stop_reason\":\"tool_use\"}"};
static const char *const FAILURE_CHUNKS[] = {"{\"error\":", "\"no\"}"};
static const char *const HTML_CHUNKS[] = {"<html>"};
static const char *const HIDDEN_ERROR_CHUNKS[] = {"{\"error\":{\"code\":429,\"message\":\"bad " WORLD_KEY "\"}}"};
static const char *const RETRY_INFO_CHUNKS[] = {
    "{\"error\":{\"details\":[{\"@type\":\"type.googleapis.com/google.rpc.RetryInfo\",\"retryDelay\":\"45s\"}]}}"};
static const char *const GEMINI_STREAM[] = {
    "data: {\"candidates\":[{\"content\":{\"parts\":[{\"text\":\"Hi\"}]}}]}\n\n",
    "data: {\"candidates\":[{\"content\":{\"parts\":[{\"text\":\" there\"}]},\"finishReason\":\"STOP\"}]}\n\n"};
static const char *const ANTHROPIC_STREAM[] = {
    "data: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"text_delta\",\"text\":\"Hi there\"}}\n\ns",
    "ecret\n\ndata: {\"type\":\"message_stop\"}\n\n"};
static const char *const SHORT_ERROR_STREAM[] = {
    "data: {\"type\":\"error\",\"error\":{\"type\":\"a k3y\",\"message\":\"Hi there\"}}\n\n",
    "data: {\"type\":\"message_stop\"}\n\n"};

static const memory_case CASES[] = {
    {"an openai reply", "open/small", 0, 200, OPENAI_WHOLE_CHUNKS, 1, FOREBAY_CONNECTOR_HANDLE_RESPONSE},
    {"a gemini reply", "gem/flash", 0, 200, GEMINI_WHOLE_CHUNKS, 1, FOREBAY_CONNECTOR_HANDLE_RESPONSE},
    {"an anthropic reply", "ant/opus", 0, 200, ANTHROPIC_WHOLE_CHUNKS, 1, FOREBAY_CONNECTOR_HANDLE_RESPONSE},
    {"an openai stream", "open/small", 1, 200, OPENAI_STREAM, 3, FOREBAY_CONNECTOR_HANDLE_STREAM},
    {"a gemini stream", "gem/flash", 1, 200, GEMINI_STREAM, 2, FOREBAY_CONNECTOR_HANDLE_STREAM},
    {"an anthropic stream", "ant/opus", 1, 200, ANTHROPIC_STREAM, 2, FOREBAY_CONNECTOR_HANDLE_STREAM},
    {"an anthropic reply as events", "ant/opus", 1, 200, ANTHROPIC_TOOL_CHUNKS, 1, FOREBAY_CONNECTOR_HANDLE_STREAM},
    {"an error inside a 200", "open/small", 0, 200, HIDDEN_ERROR_CHUNKS, 1, FOREBAY_CONNECTOR_HANDLE_FAILURE},
    {"google's 429", "open/small", 0, 429, RETRY_INFO_CHUNKS, 1, FOREBAY_CONNECTOR_HANDLE_FAILURE},
    {"a refused key", "open/small", 0, 401, FAILURE_CHUNKS, 2, FOREBAY_CONNECTOR_HANDLE_FAILURE},
    {"an upstream's 429", "open/small", 0, 429, FAILURE_CHUNKS, 2, FOREBAY_CONNECTOR_HANDLE_FAILURE},
    {"an upstream's 500", "ant/opus", 1, 500, FAILURE_CHUNKS, 2, FOREBAY_CONNECTOR_HANDLE_FAILURE},
    {"an unreadable reply", "open/small", 0, 200, HTML_CHUNKS, 1, FOREBAY_CONNECTOR_HANDLE_FAILURE},
    {"a model without a provider", "small", 0, 200, NULL, 0, FOREBAY_CONNECTOR_HANDLE_FAILURE},
    {"a skipped provider", "broken/m", 0, 200, NULL, 0, FOREBAY_CONNECTOR_HANDLE_FAILURE},
};

/** The key is `k3y`, hidden in the error's own copy. */
static const memory_case SHORT_KEY_CASE = {"a short key in a stream's error", "ant/opus", 1, 200, SHORT_ERROR_STREAM, 2,
                                           FOREBAY_CONNECTOR_HANDLE_STREAM};

/** The next event or end of a stream, asked for again with memory back when it ran out, as its contract allows. */
static void next_until_answered(connector_world *world, forebay_connector_stream *stream,
                                forebay_connector_next_answer *next) {
    forebay_connector_next_answer empty = SPISOR_INIT(forebay_connector_next_answer);
    *next = empty;
    spisor_status status = world->definition->next(world->definition->context, stream, next);
    if (status == SPISOR_OUT_OF_MEMORY) {
        CHECK(next->event == NULL && next->failure == NULL);
        fail_allocation(FAIL_ONE_ALLOCATION, 0);
        status = world->definition->next(world->definition->context, stream, next);
    }
    CHECK(status == SPISOR_OK);
}

/** Reads the stream to its end, losing no event to an allocation that failed on the way. */
static void read_whole_stream(connector_world *world, forebay_connector_stream *stream, const char *label,
                              uint64_t attempt) {
    read_reply reply;
    memset(&reply, 0, sizeof reply);
    while (reply.ended == 0) {
        forebay_connector_next_answer next;
        next_until_answered(world, stream, &next);
        if (next.kind == FOREBAY_CONNECTOR_NEXT_EVENT) {
            add_said(&reply, next.event);
        } else {
            reply.ended = next.kind;
        }
    }
    if (reply.ended != FOREBAY_CONNECTOR_NEXT_END || strcmp(reply.text, "Hi there.") != 0) {
        check_fail(label, "failing allocation %llu gave the stream \"%s\" ended %u", (unsigned long long)attempt,
                   reply.text, reply.ended);
    }
}

static void expect_nothing_left(const connector_world *world, int64_t before, const char *label, uint64_t attempt) {
    int64_t left = spisor_memory_live_blocks() - before;
    if (left != 0) {
        check_fail(label, "failing allocation %llu left %lld blocks", (unsigned long long)attempt, (long long)left);
    }
    world_expect_nothing_held(world, label);
}

static int is_empty(const forebay_connector_handle_answer *answer) {
    return answer->kind == 0 && answer->response == NULL && answer->failure == NULL && answer->stream == NULL &&
           answer->message == NULL;
}

/** One request with allocation `attempt` failing; whether that allocation was reached. */
static int handle_failing(connector_world *world, const memory_case *asked, allocation_failure_mode mode,
                          uint64_t attempt) {
    char store[WORLD_PATH_BYTES + 64];
    forebay_connector_handle_answer answer;
    snprintf(store, sizeof store, "%s/provider.open.json", world->accounts_folder);
    remove(store);
    world_script(world, asked->status, asked->chunks, asked->chunk_count);
    int64_t before = spisor_memory_live_blocks();
    fail_allocation(mode, attempt);
    spisor_status status = world_handle(world, asked->model, asked->stream, 1, &answer);
    if (answer.stream != NULL) {
        read_whole_stream(world, answer.stream, asked->label, attempt);
        end_stream(world, answer.stream);
    }
    int failed = spisor_memory_failed();
    fail_allocation(mode, 0);
    int as_required = status == SPISOR_OUT_OF_MEMORY ? is_empty(&answer) : status == SPISOR_OK;
    if (!as_required || (status == SPISOR_OK && answer.kind != asked->kind)) {
        check_fail(asked->label, "failing allocation %llu answered status %d, kind %u: %s",
                   (unsigned long long)attempt, (int)status, answer.kind,
                   answer.message == NULL ? "-" : answer.message);
    }
    world_release(world, &answer);
    expect_nothing_left(world, before, asked->label, attempt);
    return failed;
}

static void handle_with_every_failure(connector_world *world, const memory_case *asked) {
    for (int mode = FAIL_ONE_ALLOCATION; mode < ALLOCATION_FAILURE_MODES; mode++) {
        uint64_t attempt = 1;
        while (attempt < MOST_ATTEMPTS && check_failures == 0 &&
               handle_failing(world, asked, (allocation_failure_mode)mode, attempt)) {
            attempt++;
        }
        CHECK(attempt < MOST_ATTEMPTS);
        printf("%s%s: %llu allocations\n", asked->label, allocation_failure_mode_name((allocation_failure_mode)mode),
               (unsigned long long)attempt - 1);
    }
}

/** A request on a key that cools, whose store says it was last seen a day later than the clock does now. */
static int cooling_failing(connector_world *world, allocation_failure_mode mode, uint64_t attempt) {
    char store[WORLD_PATH_BYTES + 64];
    char text[256];
    forebay_connector_handle_answer answer;
    snprintf(store, sizeof store, "%s/provider.open.json", world->accounts_folder);
    snprintf(text, sizeof text,
             "{\"accounts\": [{\"id\": \"1\", \"cooldownReason\": \"key refused with 403\", "
             "\"lastUsed\": %.0f, \"coolingDownUntil\": %.0f}]}",
             world_clock + 86400000, world_clock + 86460000);
    world_write(store, text);
    int64_t before = spisor_memory_live_blocks();
    fail_allocation(mode, attempt);
    spisor_status status = world_handle(world, "open/small", 0, 1, &answer);
    int failed = spisor_memory_failed();
    fail_allocation(mode, 0);
    if (status == SPISOR_OUT_OF_MEMORY) {
        CHECK(is_empty(&answer));
    } else if (answer.kind != FOREBAY_CONNECTOR_HANDLE_THROWN) {
        expect_own_failure(&answer, 401, "FOREBAY_REPLY_API_ERROR", "refused the key");
        expect_wait(&answer, 60000);
    }
    world_release(world, &answer);
    expect_nothing_left(world, before, "a cooling key", attempt);
    return failed;
}

/** An Anthropic request with two beta headers and an older OpenAI one, whose extensions are extended. */
static int asking_failing(connector_world *world, const char *model, allocation_failure_mode mode, uint64_t attempt) {
    static const forebay_pair BETAS[] = {{"anthropic-beta", "one"}, {"anthropic-beta", "two"}, {"d", "e"}};
    static const spisor_entry NOTES[] = {{"x", 1, {SPISOR_VALUE_BOOLEAN, 1, 0, NULL, 0, NULL, NULL, 0}}};
    static const spisor_value EXTENSIONS = {SPISOR_VALUE_RECORD, 0, 0, NULL, 0, NULL, NOTES, 1};
    asked_request asked;
    forebay_connector_handle_argument argument = SPISOR_INIT(forebay_connector_handle_argument);
    forebay_connector_handle_answer answer = SPISOR_INIT(forebay_connector_handle_answer);
    ask_for(&asked, model, 0);
    asked.request.extensions = &EXTENSIONS;
    argument.request = &asked.request;
    argument.headers = BETAS;
    argument.header_count = sizeof BETAS / sizeof *BETAS;
    world_script(world, 500, NULL, 0);
    int64_t before = spisor_memory_live_blocks();
    fail_allocation(mode, attempt);
    spisor_status status = world->definition->handle(world->definition->context, &argument, &answer, NULL);
    int failed = spisor_memory_failed();
    fail_allocation(mode, 0);
    CHECK(status == SPISOR_OK || (status == SPISOR_OUT_OF_MEMORY && is_empty(&answer)));
    world_release(world, &answer);
    expect_nothing_left(world, before, model, attempt);
    return failed;
}

static int betas_failing(connector_world *world, allocation_failure_mode mode, uint64_t attempt) {
    return asking_failing(world, "ant/opus", mode, attempt);
}

static int older_failing(connector_world *world, allocation_failure_mode mode, uint64_t attempt) {
    return asking_failing(world, "old/small", mode, attempt);
}

/** Has the connector warn anew, which else keeps what it warned of past the call. */
static void forget_warnings(connector_world *world) {
    said_once_free(world->connector->warned);
    world->connector->warned = said_once_create();
}

static int models_failing(connector_world *world, allocation_failure_mode mode, uint64_t attempt) {
    forebay_connector_models_answer answer = SPISOR_INIT(forebay_connector_models_answer);
    int64_t before = spisor_memory_live_blocks();
    world->log[0] = '\0';
    fail_allocation(mode, attempt);
    spisor_status status = world->definition->models(world->definition->context, &answer, NULL);
    int failed = spisor_memory_failed();
    fail_allocation(mode, 0);
    CHECK(status == SPISOR_OK ? answer.model_count == 3
                              : status == SPISOR_OUT_OF_MEMORY && answer.storage == NULL);
    world->definition->release_models_answer(world->definition->context, &answer);
    forget_warnings(world);
    expect_nothing_left(world, before, "models", attempt);
    return failed;
}

static int open_failing(connector_world *world, allocation_failure_mode mode, uint64_t attempt) {
    int64_t before = spisor_memory_live_blocks();
    fail_allocation(mode, attempt);
    custom_connector *connector = custom_connector_open(&world->hooks);
    int failed = spisor_memory_failed();
    fail_allocation(mode, 0);
    CHECK((connector == NULL) == (failed != 0));
    custom_connector_close(connector);
    expect_nothing_left(world, before, "opening the provider", attempt);
    return failed;
}

/** A connector of its own each time, since it remembers the model it logged. */
static int lowered_failing(connector_world *world, allocation_failure_mode mode, uint64_t attempt) {
    int64_t before = spisor_memory_live_blocks();
    custom_connector *connector = custom_connector_open(&world->hooks);
    forebay_ir_thinking thinking = {sizeof thinking, 1, 1, 20000};
    asked_request asked;
    ask_for(&asked, "ant/opus", 0);
    asked.request.max_tokens = 32000;
    asked.request.thinking = &thinking;
    forebay_connector_handle_argument argument = SPISOR_INIT(forebay_connector_handle_argument);
    forebay_connector_handle_answer answer = SPISOR_INIT(forebay_connector_handle_answer);
    argument.request = &asked.request;
    fail_allocation(mode, attempt);
    spisor_status status = connector->definition.handle(connector->definition.context, &argument, &answer, NULL);
    int failed = spisor_memory_failed();
    fail_allocation(mode, 0);
    CHECK(status == SPISOR_OK || status == SPISOR_OUT_OF_MEMORY);
    connector->definition.release_handle_answer(connector->definition.context, &answer);
    custom_connector_close(connector);
    expect_nothing_left(world, before, "a lowered maximum", attempt);
    return failed;
}

/** The action `index` of the keys service called for the provider open, with allocation `attempt` failing. */
static int action_failing(connector_world *world, size_t index, allocation_failure_mode mode, uint64_t attempt) {
    static const weivel_standard_entry ENTRIES[] = {
        {"provider", 8, {WEIVEL_STANDARD_VALUE_TEXT, 0, 0, "open", 4, NULL, NULL, 0}},
        {"key", 3, {WEIVEL_STANDARD_VALUE_TEXT, 0, 0, WORLD_KEY, sizeof WORLD_KEY - 1, NULL, NULL, 0}},
    };
    static const weivel_standard_value ARGUMENTS = {WEIVEL_STANDARD_VALUE_RECORD, 0, 0, NULL, 0, NULL, ENTRIES, 2};
    plugin_keys keys;
    weivel_c_operation_answer answer = WEIVEL_INIT(weivel_c_operation_answer);
    plugin_keys_describe(&keys, world->connector);
    int64_t before = spisor_memory_live_blocks();
    fail_allocation(mode, attempt);
    weivel_c_status status = keys.operations[index].call(keys.operations[index].data, &ARGUMENTS, &answer);
    int failed = spisor_memory_failed();
    fail_allocation(mode, 0);
    if (status != WEIVEL_C_STATUS_OK && status != WEIVEL_C_STATUS_OUT_OF_MEMORY) {
        check_fail(keys.operations[index].name, "failing allocation %llu answered %d: %s",
                   (unsigned long long)attempt, (int)status, answer.reason == NULL ? "-" : answer.reason);
    }
    if (answer.release != NULL) {
        answer.release(answer.release_data, &answer);
    }
    expect_nothing_left(world, before, keys.operations[index].name, attempt);
    return failed;
}

/** The accounts operation over a provider with several accounts. */
static int accounts_failing(connector_world *world, allocation_failure_mode mode, uint64_t attempt) {
    forebay_connector_accounts_argument argument = SPISOR_INIT(forebay_connector_accounts_argument);
    forebay_connector_accounts_answer answer = SPISOR_INIT(forebay_connector_accounts_answer);
    argument.model = "open/small";
    int64_t before = spisor_memory_live_blocks();
    fail_allocation(mode, attempt);
    spisor_status status = world->definition->accounts(world->definition->context, &argument, &answer, NULL);
    int failed = spisor_memory_failed();
    fail_allocation(mode, 0);
    CHECK(status == SPISOR_OK ? answer.count == 2 : status == SPISOR_OUT_OF_MEMORY && answer.storage == NULL);
    world->definition->release_accounts_answer(world->definition->context, &answer);
    expect_nothing_left(world, before, "the accounts", attempt);
    return failed;
}

static int set_failing(connector_world *world, allocation_failure_mode mode, uint64_t attempt) {
    return action_failing(world, 0, mode, attempt);
}

static void leave_a_key_without_an_provider(connector_world *world) {
    char notes[WORLD_PATH_BYTES + 64];
    snprintf(notes, sizeof notes, "%s/keys.json", world->accounts_folder);
    world_write(notes, "{\"accounts\": [{\"id\": \"gone\"}]}");
    CHECK(world_set_secret(world, "provider.gone.key.1", (const uint8_t *)"key", 3, NULL) == WEIVEL_STATUS_OK);
}

static int list_failing(connector_world *world, allocation_failure_mode mode, uint64_t attempt) {
    return action_failing(world, 2, mode, attempt);
}

static int remove_failing(connector_world *world, allocation_failure_mode mode, uint64_t attempt) {
    return action_failing(world, 1, mode, attempt);
}

static int pause_failing(connector_world *world, allocation_failure_mode mode, uint64_t attempt) {
    return action_failing(world, 3, mode, attempt);
}

static int forget_failing(connector_world *world, allocation_failure_mode mode, uint64_t attempt) {
    return action_failing(world, 5, mode, attempt);
}

static void give_two_accounts(connector_world *world) {
    char store[WORLD_PATH_BYTES + 64];
    snprintf(store, sizeof store, "%s/provider.open.json", world->accounts_folder);
    world_write(store, "{\"accounts\": [{\"id\": \"1\"}, {\"id\": \"2\", \"name\": \"work\", \"rank\": 1}]}");
    CHECK(world_set_secret(world, "provider.open.key.1", (const uint8_t *)"https://open.example one-key", 28, NULL) ==
          WEIVEL_STATUS_OK);
    CHECK(world_set_secret(world, "provider.open.key.2", (const uint8_t *)"https://open.example two-key", 28, NULL) ==
          WEIVEL_STATUS_OK);
}

/** Adds an account to one that has a key, as it stood before each attempt. */
static int add_failing(connector_world *world, allocation_failure_mode mode, uint64_t attempt) {
    char store[WORLD_PATH_BYTES + 64];
    snprintf(store, sizeof store, "%s/provider.open.json", world->accounts_folder);
    remove(store);
    snprintf(store, sizeof store, "%s/keys.json", world->accounts_folder);
    remove(store);
    world_remove_secret(world, "provider.open.key.2", NULL);
    return action_failing(world, 6, mode, attempt);
}

/** Asked of a provider with several accounts, which one is meant is asked back. */
static int remove_one_failing(connector_world *world, allocation_failure_mode mode, uint64_t attempt) {
    return action_failing(world, 7, mode, attempt);
}

static int put_first_failing(connector_world *world, allocation_failure_mode mode, uint64_t attempt) {
    return action_failing(world, 8, mode, attempt);
}

static int try_again_failing(connector_world *world, allocation_failure_mode mode, uint64_t attempt) {
    return action_failing(world, 9, mode, attempt);
}

typedef int (*failing_step)(connector_world *world, allocation_failure_mode mode, uint64_t attempt);

static void with_every_failure(connector_world *world, failing_step step, const char *label) {
    for (int mode = FAIL_ONE_ALLOCATION; mode < ALLOCATION_FAILURE_MODES; mode++) {
        uint64_t attempt = 1;
        while (attempt < MOST_ATTEMPTS && check_failures == 0 && step(world, (allocation_failure_mode)mode, attempt)) {
            attempt++;
        }
        CHECK(attempt < MOST_ATTEMPTS);
        printf("%s%s: %llu allocations\n", label, allocation_failure_mode_name((allocation_failure_mode)mode),
               (unsigned long long)attempt - 1);
    }
}

/** Has the connector say its lines and be refused anew, whose notes it else keeps past the request. */
static void forget_said_lines(connector_world *world) {
    said_once_free(world->connector->notes);
    world->connector->notes = said_once_create();
    refused_thinking_free(world->connector->refused);
    world->connector->refused = refused_thinking_create();
}

/** An openai-responses request that gives back thinking, names an effort and holds what the format has no place for. */
static int thinking_failing(connector_world *world, uint32_t stream, allocation_failure_mode mode, uint64_t attempt) {
    static const char SIGNATURE[] = "$responses:{\"origin\":\"res/1/large at https://res.example\",\"item\":{\"type\":\"reasoning\","
                                    "\"encrypted_content\":\"S\"}}";
    asked_request asked;
    forebay_ir_block thought[2] = {{0}};
    forebay_ir_message messages[2];
    forebay_connector_handle_argument argument = SPISOR_INIT(forebay_connector_handle_argument);
    forebay_connector_handle_answer answer = SPISOR_INIT(forebay_connector_handle_answer);
    ask_for(&asked, "res/large", stream);
    thought[0].kind = FOREBAY_IR_BLOCK_THINKING;
    thought[0].text = "";
    thought[0].signature = SIGNATURE;
    thought[1] = asked.block;
    messages[0] = asked.message;
    messages[1] = asked.message;
    messages[1].role = "assistant";
    messages[1].content = thought;
    messages[1].content_count = 2;
    asked.request.messages = messages;
    asked.request.message_count = 2;
    asked.request.effort = "max";
    asked.request.has_top_k = 1;
    argument.request = &asked.request;
    int64_t before = spisor_memory_live_blocks();
    fail_allocation(mode, attempt);
    spisor_status status = world->definition->handle(world->definition->context, &argument, &answer, NULL);
    if (answer.stream != NULL) {
        read_whole_stream(world, answer.stream, "a stream with thinking", attempt);
        end_stream(world, answer.stream);
    }
    int failed = spisor_memory_failed();
    fail_allocation(mode, 0);
    CHECK(status == SPISOR_OK || (status == SPISOR_OUT_OF_MEMORY && is_empty(&answer)));
    world_release(world, &answer);
    forget_said_lines(world);
    expect_nothing_left(world, before, "an openai-responses request", attempt);
    return failed;
}

static int thinking_whole_failing(connector_world *world, allocation_failure_mode mode, uint64_t attempt) {
    return thinking_failing(world, 0, mode, attempt);
}

static int thinking_stream_failing(connector_world *world, allocation_failure_mode mode, uint64_t attempt) {
    return thinking_failing(world, 1, mode, attempt);
}

static const char *const RESPONSES_WHOLE_CHUNKS[] = {RESPONSES_WHOLE};
static const char *const REFUSED_THINKING_CHUNKS[] = {"{\"error\":{\"code\":\"invalid_encrypted_content\"}}"};
static const char *const RESPONSES_STREAM[] = {
    "data: {\"type\":\"response.output_item.done\",\"output_index\":0,\"item\":{\"type\":\"reasoning\",\"id\":\"r\","
    "\"summary\":[],\"encrypted_content\":\"S\"}}\n\ndata: {\"type\":\"response.output_text.delta\",\"output_index\":1,",
    "\"content_index\":0,\"delta\":\"Hi there\"}\n\ndata: {\"type\":\"response.completed\",\"response\":"
    "{\"status\":\"completed\"}}\n\n"};

static void answer_thinking_with_every_failure(connector_world *world) {
    world_set(world, "{\"providers\": [{\"id\": \"res\", \"baseUrl\": \"https://res.example/v1\", "
                     "\"format\": \"openai-responses\", \"efforts\": [\"low\"], \"models\": [\"large\"]}]}");
    world_give_key(world, "res", WORLD_KEY);
    world_script(world, 200, RESPONSES_WHOLE_CHUNKS, 1);
    with_every_failure(world, thinking_whole_failing, "a reply to thinking");
    world_script(world, 200, RESPONSES_STREAM, 2);
    with_every_failure(world, thinking_stream_failing, "a stream with thinking");
    world_script(world, 400, REFUSED_THINKING_CHUNKS, 1);
    with_every_failure(world, thinking_whole_failing, "thinking that is refused");
    with_every_failure(world, list_failing, "providers with efforts");
    CHECK(world_remove_secret(world, "provider.res.key.1", NULL) == WEIVEL_STATUS_OK);
}

/** One provider whose models have sizes and one skipped for a wrong size. */
#define SIZED_PROVIDERS                                                                                             \
    "{\"providers\": ["                                                                                             \
    "{\"id\": \"open\", \"baseUrl\": \"https://open.example/v1\", \"format\": \"openai\", \"context\": 32768, "       \
    "\"models\": [\"small\", \"other\", {\"id\": \"large\", \"context\": 131072, \"output\": 8192}]}, "              \
    "{\"id\": \"wrong\", \"baseUrl\": \"https://wrong.example\", \"format\": \"openai\", "                          \
    "\"models\": [{\"id\": \"small\", \"context\": 0}]}]}"

int main(void) {
    spisor_json_use_library_allocator();
    connector_world world;
    world_open(&world);
    for (size_t index = 0; index < sizeof CASES / sizeof CASES[0]; index++) {
        handle_with_every_failure(&world, &CASES[index]);
    }
    world_give_key(&world, "ant", "k3y");
    handle_with_every_failure(&world, &SHORT_KEY_CASE);
    with_every_failure(&world, cooling_failing, "a cooling key");
    with_every_failure(&world, models_failing, "models");
    with_every_failure(&world, betas_failing, "two beta headers");
    world_set(&world, "{\"providers\": [{\"id\": \"ant\", \"baseUrl\": \"https://ant.example/v1\", "
                      "\"format\": \"anthropic\", \"models\": [\"opus\"], \"headers\": [{\"name\": \"a\", \"value\": \"b\"}, "
                      "{\"name\": \"c\", \"from\": [\"d\"]}]}]}");
    with_every_failure(&world, betas_failing, "named headers");
    world_set(&world, "{\"idle_seconds\": 0, \"providers\": [{\"id\": \"old\", \"baseUrl\": \"https://o.example\", "
                      "\"format\": \"openai\", \"dialect\": \"older\", \"models\": [\"small\"]}, "
                      "{\"id\": \"open\", \"baseUrl\": \"https://open.example/v1\", \"format\": \"openai\", "
                      "\"models\": [\"small\"]}]}");
    world_give_key(&world, "old", WORLD_KEY);
    with_every_failure(&world, older_failing, "an older provider");
    with_every_failure(&world, open_failing, "opening the provider");
    with_every_failure(&world, set_failing, "set-key");
    world_set(&world, WORLD_IN_CLEAR);
    with_every_failure(&world, set_failing, "set-key in clear");
    with_every_failure(&world, models_failing, "models in clear");
    world_set(&world, "{\"providers\": [{\"id\": \"ant\", \"baseUrl\": \"https://ant.example/v1\", "
                      "\"format\": \"anthropic\", \"output\": 16384, \"models\": [\"opus\"]}]}");
    world_script(&world, 200, ANTHROPIC_WHOLE_CHUNKS, 1);
    with_every_failure(&world, lowered_failing, "a lowered maximum");
    answer_thinking_with_every_failure(&world);
    world_set(&world, SIZED_PROVIDERS);
    with_every_failure(&world, models_failing, "models with sizes");
    with_every_failure(&world, list_failing, "providers with sizes");
    give_two_accounts(&world);
    with_every_failure(&world, accounts_failing, "the accounts");
    with_every_failure(&world, list_failing, "providers with two accounts");
    with_every_failure(&world, remove_one_failing, "remove-account");
    with_every_failure(&world, put_first_failing, "first-account");
    with_every_failure(&world, try_again_failing, "try-again");
    with_every_failure(&world, add_failing, "add-account");
    leave_a_key_without_an_provider(&world);
    with_every_failure(&world, list_failing, "providers");
    with_every_failure(&world, pause_failing, "pause");
    with_every_failure(&world, list_failing, "a paused provider");
    with_every_failure(&world, forget_failing, "remove");
    with_every_failure(&world, remove_failing, "remove-key");
    world_close(&world);
    return check_summary("out_of_memory_test");
}
