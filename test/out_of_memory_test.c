/**
 * @file
 * Fails every allocation of the provider's operations and actions, one at a time and from that one on. Each failure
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
static const char *const FAILURE_CHUNKS[] = {"{\"error\":", "\"no\"}"};
static const char *const HTML_CHUNKS[] = {"<html>"};

static const memory_case CASES[] = {
    {"an openai reply", "open/small", 0, 200, OPENAI_WHOLE_CHUNKS, 1, FOREBAY_PROVIDER_HANDLE_RESPONSE},
    {"a gemini reply", "gem/flash", 0, 200, GEMINI_WHOLE_CHUNKS, 1, FOREBAY_PROVIDER_HANDLE_RESPONSE},
    {"an anthropic reply", "ant/opus", 0, 200, ANTHROPIC_WHOLE_CHUNKS, 1, FOREBAY_PROVIDER_HANDLE_RESPONSE},
    {"an openai stream", "open/small", 1, 200, OPENAI_STREAM, 3, FOREBAY_PROVIDER_HANDLE_STREAM},
    {"an upstream's 429", "open/small", 0, 429, FAILURE_CHUNKS, 2, FOREBAY_PROVIDER_HANDLE_FAILURE},
    {"an upstream's 500", "ant/opus", 1, 500, FAILURE_CHUNKS, 2, FOREBAY_PROVIDER_HANDLE_FAILURE},
    {"an unreadable reply", "open/small", 0, 200, HTML_CHUNKS, 1, FOREBAY_PROVIDER_HANDLE_FAILURE},
    {"a model without an endpoint", "small", 0, 200, NULL, 0, FOREBAY_PROVIDER_HANDLE_FAILURE},
    {"a skipped endpoint", "broken/m", 0, 200, NULL, 0, FOREBAY_PROVIDER_HANDLE_FAILURE},
};

/** The next event or end of a stream, asked for again with memory back when it ran out, as its contract allows. */
static void next_until_answered(provider_world *world, forebay_provider_stream *stream,
                                forebay_provider_next_answer *next) {
    forebay_provider_next_answer empty = SPISOR_INIT(forebay_provider_next_answer);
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
static void read_whole_stream(provider_world *world, forebay_provider_stream *stream, const char *label,
                              uint64_t attempt) {
    read_reply reply;
    memset(&reply, 0, sizeof reply);
    while (reply.ended == 0) {
        forebay_provider_next_answer next;
        next_until_answered(world, stream, &next);
        if (next.kind == FOREBAY_PROVIDER_NEXT_EVENT) {
            add_said(&reply, next.event);
        } else {
            reply.ended = next.kind;
        }
    }
    if (reply.ended != FOREBAY_PROVIDER_NEXT_END || strcmp(reply.text, "Hi there.") != 0) {
        check_fail(label, "failing allocation %llu gave the stream \"%s\" ended %u", (unsigned long long)attempt,
                   reply.text, reply.ended);
    }
}

static void expect_nothing_left(const provider_world *world, int64_t before, const char *label, uint64_t attempt) {
    int64_t left = spisor_memory_live_blocks() - before;
    if (left != 0) {
        check_fail(label, "failing allocation %llu left %lld blocks", (unsigned long long)attempt, (long long)left);
    }
    world_expect_nothing_held(world, label);
}

static int is_empty(const forebay_provider_handle_answer *answer) {
    return answer->kind == 0 && answer->response == NULL && answer->failure == NULL && answer->stream == NULL &&
           answer->message == NULL;
}

/** One request with allocation `attempt` failing; whether that allocation was reached. */
static int handle_failing(provider_world *world, const memory_case *asked, allocation_failure_mode mode,
                          uint64_t attempt) {
    char store[WORLD_PATH_BYTES + 64];
    forebay_provider_handle_answer answer;
    snprintf(store, sizeof store, "%s/endpoint.open.json", world->accounts_folder);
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

static void handle_with_every_failure(provider_world *world, const memory_case *asked) {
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

static int models_failing(provider_world *world, allocation_failure_mode mode, uint64_t attempt) {
    forebay_provider_models_answer answer = SPISOR_INIT(forebay_provider_models_answer);
    int64_t before = spisor_memory_live_blocks();
    world->log[0] = '\0';
    fail_allocation(mode, attempt);
    spisor_status status = world->definition->models(world->definition->context, &answer, NULL);
    int failed = spisor_memory_failed();
    fail_allocation(mode, 0);
    CHECK(status == SPISOR_OK ? answer.provider.model_count == 3
                              : status == SPISOR_OUT_OF_MEMORY && answer.storage == NULL);
    world->definition->release_models_answer(world->definition->context, &answer);
    expect_nothing_left(world, before, "models", attempt);
    return failed;
}

static int open_failing(provider_world *world, allocation_failure_mode mode, uint64_t attempt) {
    int64_t before = spisor_memory_live_blocks();
    fail_allocation(mode, attempt);
    custom_provider *provider = custom_provider_open(&world->hooks);
    int failed = spisor_memory_failed();
    fail_allocation(mode, 0);
    CHECK((provider == NULL) == (failed != 0));
    custom_provider_close(provider);
    expect_nothing_left(world, before, "opening the provider", attempt);
    return failed;
}

/** The action `index` of the keys service called for the endpoint open, with allocation `attempt` failing. */
static int action_failing(provider_world *world, size_t index, allocation_failure_mode mode, uint64_t attempt) {
    static const weivel_standard_entry ENTRIES[] = {
        {"endpoint", 8, {WEIVEL_STANDARD_VALUE_TEXT, 0, 0, "open", 4, NULL, NULL, 0}},
        {"key", 3, {WEIVEL_STANDARD_VALUE_TEXT, 0, 0, WORLD_KEY, sizeof WORLD_KEY - 1, NULL, NULL, 0}},
    };
    static const weivel_standard_value ARGUMENTS = {WEIVEL_STANDARD_VALUE_RECORD, 0, 0, NULL, 0, NULL, ENTRIES, 2};
    plugin_keys keys;
    weivel_c_operation_answer answer = WEIVEL_INIT(weivel_c_operation_answer);
    plugin_keys_describe(&keys, world->provider);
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

static int set_failing(provider_world *world, allocation_failure_mode mode, uint64_t attempt) {
    return action_failing(world, 0, mode, attempt);
}

static int list_failing(provider_world *world, allocation_failure_mode mode, uint64_t attempt) {
    return action_failing(world, 2, mode, attempt);
}

static int remove_failing(provider_world *world, allocation_failure_mode mode, uint64_t attempt) {
    return action_failing(world, 1, mode, attempt);
}

typedef int (*failing_step)(provider_world *world, allocation_failure_mode mode, uint64_t attempt);

static void with_every_failure(provider_world *world, failing_step step, const char *label) {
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

int main(void) {
    spisor_json_use_library_allocator();
    provider_world world;
    world_open(&world);
    for (size_t index = 0; index < sizeof CASES / sizeof CASES[0]; index++) {
        handle_with_every_failure(&world, &CASES[index]);
    }
    with_every_failure(&world, models_failing, "models");
    with_every_failure(&world, open_failing, "opening the provider");
    with_every_failure(&world, set_failing, "set-key");
    with_every_failure(&world, list_failing, "endpoints");
    with_every_failure(&world, remove_failing, "remove-key");
    world_close(&world);
    return check_summary("out_of_memory_test");
}
