/**
 * @file
 * src/plugin.c on a host whose context is this file, ended in the order weivel/c's program ends a run: the plugin is
 * deactivated first, and only then are the calls into it waited for and what they answered released, all through the
 * definition the plugin provided.
 */

#include "answers.h"
#include "plugin.h"
#include "plugin_keys.h"
#include "spisor/setting_shape.h"

#include <weivel/c/context.h>
#include <weivel/c/context/operations.h>
#include <weivel/c/host/entry.h>

#define HOST_CONTEXT ((weivel_c_context *)&host)
#define DEACTIVATIONS 20

/** What the plugin finds at its host and what it gave it. */
typedef struct fake_host {
    provider_world world;
    weivel_standard_paths paths;
    weivel_standard_config config;
    weivel_standard_log log;
    const char *missing_service;
    int refuse_methods;
    const forebay_provider_definition *provided;
    const weivel_c_methods *methods;
} fake_host;

static fake_host host;

/** The plugin's one export, which a host finds by its name. */
weivel_c_status weivel_c_plugin_entry(weivel_c_entry *entry);

static weivel_status plugin_folder(void *context, const char **directory) {
    (void)context;
    *directory = host.world.folder;
    return WEIVEL_STATUS_OK;
}

static weivel_status get_tree(void *context, const char *key, weivel_standard_value_tree *tree,
                              weivel_standard_service_refusal *refusal) {
    (void)context;
    (void)refusal;
    spisor_value_tree built = SPISOR_INIT(spisor_value_tree);
    CHECK(world_read_setting(&host.world, key, &built) == SPISOR_OK);
    memcpy(&tree->root, &built.root, sizeof built.root);
    tree->storage = built.storage;
    return WEIVEL_STATUS_OK;
}

static void release_tree(void *context, weivel_standard_value_tree *tree) {
    (void)context;
    spisor_value_tree built = SPISOR_INIT(spisor_value_tree);
    memcpy(&built.root, &tree->root, sizeof built.root);
    built.storage = tree->storage;
    spisor_value_release(&built);
}

static weivel_status write_log(void *context, uint32_t level, const char *message, const weivel_standard_value *fields,
                               weivel_standard_service_refusal *refusal) {
    CHECK(context == &host && fields == NULL && refusal == NULL);
    CHECK(level == WEIVEL_STANDARD_LOG_WARN || level == WEIVEL_STANDARD_LOG_INFO);
    world_log(&host.world, level == WEIVEL_STANDARD_LOG_WARN ? PROVIDER_LOG_WARNING : PROVIDER_LOG_INFO, message);
    return WEIVEL_STATUS_OK;
}

typedef struct named_service {
    const char *id;
    const void *service;
} named_service;

weivel_c_status weivel_c_context_get_service(weivel_c_context *context, const char *id, void **service,
                                             weivel_c_refusal *refusal) {
    const named_service services[] = {
        {"http", &host.world.http.definition},         {"accounts", forebay_accounts_definition_of()},
        {"openai", forebay_openai_definition_of()},    {"gemini", forebay_gemini_definition_of()},
        {"responses", forebay_responses_definition_of()},
        {"anthropic", forebay_anthropic_definition_of()}, {"weivel.config", &host.config},
        {"weivel.paths", &host.paths},                 {"weivel.secrets", &host.world.secrets_definition},
        {"weivel.log", &host.log},
    };
    (void)context;
    (void)refusal;
    *service = NULL;
    for (size_t index = 0; index < sizeof services / sizeof services[0]; index++) {
        int offered = host.missing_service == NULL || strcmp(host.missing_service, id) != 0;
        if (offered && strcmp(services[index].id, id) == 0) {
            *service = (void *)services[index].service;
        }
    }
    return *service == NULL ? WEIVEL_C_STATUS_NONE : WEIVEL_C_STATUS_OK;
}

/** @implNote The real host prints this one to its own standard error, which nobody sees beside an application. */
weivel_c_status weivel_c_context_log(weivel_c_context *context, uint32_t level, const char *text) {
    (void)context;
    (void)level;
    check_fail("the context's log", "was given %s, which no file keeps", text);
    return WEIVEL_C_STATUS_OK;
}

weivel_c_status weivel_c_context_provide_capability(weivel_c_context *context, const char *id, void *implementation,
                                                    weivel_handle *handle, weivel_c_refusal *refusal) {
    (void)context;
    (void)handle;
    (void)refusal;
    CHECK(strcmp(id, "forebay.provider") == 0);
    host.provided = implementation;
    return WEIVEL_C_STATUS_OK;
}

weivel_c_status weivel_c_context_register_methods(weivel_c_context *context, const char *id,
                                                  const struct weivel_c_methods *methods,
                                                  const weivel_c_capacity_answerer *answerer, weivel_handle *handle,
                                                  weivel_c_refusal *refusal) {
    (void)context;
    (void)answerer;
    (void)handle;
    (void)refusal;
    CHECK(strcmp(id, "custom-provider:keys") == 0);
    host.methods = methods;
    return host.refuse_methods ? WEIVEL_C_STATUS_FAILED : WEIVEL_C_STATUS_OK;
}

static void open_host(void) {
    memset(&host, 0, sizeof host);
    world_open(&host.world);
    host.paths.size = (uint32_t)sizeof host.paths;
    host.paths.plugin = plugin_folder;
    host.config.size = (uint32_t)sizeof host.config;
    host.config.get_tree = get_tree;
    host.config.release_tree = release_tree;
    host.log.size = (uint32_t)sizeof host.log;
    host.log.context = &host;
    host.log.write = write_log;
}

static uint32_t activated(const char **reason) {
    weivel_c_entry entry;
    memset(&entry, 0, sizeof entry);
    CHECK(weivel_c_plugin_entry(&entry) == WEIVEL_C_STATUS_OK);
    return entry.activate(NULL, HOST_CONTEXT, NULL, reason);
}

static void deactivated(void) {
    weivel_c_entry entry;
    const char *reason = NULL;
    memset(&entry, 0, sizeof entry);
    CHECK(weivel_c_plugin_entry(&entry) == WEIVEL_C_STATUS_OK);
    CHECK(entry.deactivate(NULL, HOST_CONTEXT, NULL, &reason) == WEIVEL_C_ENTRY_DONE);
}

/** A host whose plugin is active, called through what it provided from then on. */
static void open_active_host(void) {
    const char *reason = NULL;
    open_host();
    if (activated(&reason) != WEIVEL_C_ENTRY_DONE) {
        check_fail("activation", "failed: %s", reason == NULL ? "(no reason)" : reason);
    }
    host.world.definition = host.provided;
}

static void serves_through_what_it_provides(void) {
    open_active_host();
    expect_served(&host.world, "open/small", OPENAI_WHOLE);
    CHECK(host.methods != NULL && host.methods->count == PLUGIN_KEYS_COUNT);
    deactivated();
    world_close(&host.world);
}

static void its_lines_go_to_the_log_the_host_keeps(void) {
    forebay_provider_models_answer models = SPISOR_INIT(forebay_provider_models_answer);
    open_active_host();
    host.world.log[0] = '\0';
    CHECK(host.provided->models(host.provided->context, &models, NULL) == SPISOR_OK);
    host.provided->release_models_answer(host.provided->context, &models);
    CHECK(strstr(host.world.log, "warn custom-provider skips the provider broken") != NULL);
    deactivated();
    world_close(&host.world);
}

static void its_lines_are_one_line_and_none_follows_the_deactivation(void) {
    open_active_host();
    const provider_hooks *hooks = &((const custom_provider *)host.provided)->hooks;
    host.world.log[0] = '\0';
    hooks->log(hooks->log_data, PROVIDER_LOG_WARNING, "one\nline");
    CHECK(strcmp(host.world.log, "warn oneline\n") == 0);
    deactivated();
    CHECK(hooks->log_data == NULL);
    hooks->log(hooks->log_data, PROVIDER_LOG_WARNING, "too late");
    CHECK(strstr(host.world.log, "too late") == NULL);
    world_close(&host.world);
}

static void fails_to_activate_naming_what_the_host_lacks(const char *service, const char *part) {
    const char *reason = NULL;
    open_host();
    host.missing_service = service;
    CHECK(activated(&reason) == WEIVEL_C_ENTRY_FAILED);
    if (reason == NULL || strstr(reason, part) == NULL) {
        check_fail(service, "failed with %s", reason == NULL ? "(no reason)" : reason);
    }
    world_close(&host.world);
}

typedef struct asking {
    uint32_t stream;
    forebay_provider_handle_answer answer;
    spisor_status status;
} asking;

static void ask_on_thread(void *data) {
    asking *call = data;
    call->status = world_handle(&host.world, "open/small", call->stream, 7, &call->answer);
}

/** Deactivation ends a request its upstream never answers, and what it answered is released afterwards. */
static void fails_to_activate_on_a_http_that_cannot_tell_what_travels_in_clear(void) {
    const char *reason = NULL;
    open_host();
    host.world.http.definition.size = (uint32_t)offsetof(runtime_http, clear_note);
    CHECK(activated(&reason) == WEIVEL_C_ENTRY_FAILED);
    CHECK(reason != NULL && strstr(reason, "travels in clear") != NULL);
    world_close(&host.world);
}

static void deactivation_ends_a_handle_that_waits(void) {
    test_thread thread;
    asking call = {0, {0}, SPISOR_OK};
    open_active_host();
    world_script(&host.world, 200, NULL, 0);
    host.world.http.script.hold_open = 1;
    CHECK(start_test_thread(&thread, ask_on_thread, &call));
    fake_wait_until_held(&host.world.http);
    deactivated();
    CHECK(host.world.http.live_cancels == 0);
    join_test_thread(&thread);
    CHECK(call.status == SPISOR_OK);
    expect_thrown(&call.answer, "custom-provider: the request was cancelled");
    world_release(&host.world, &call.answer);
    world_close(&host.world);
}

/** Every handle racing the deactivation answers, whether it began before, during or after it. */
static void a_handle_racing_the_deactivation_always_answers(void) {
    for (int round = 0; round < DEACTIVATIONS; round++) {
        test_thread thread;
        asking call = {1, {0}, SPISOR_OK};
        open_active_host();
        world_script(&host.world, 200, OPENAI_STREAM, 3);
        CHECK(start_test_thread(&thread, ask_on_thread, &call));
        deactivated();
        join_test_thread(&thread);
        CHECK(call.status == SPISOR_OK && call.answer.kind != 0);
        end_stream(&host.world, call.answer.stream);
        world_release(&host.world, &call.answer);
        world_close(&host.world);
    }
}

static void answers_held_over_the_deactivation_are_released_after_it(void) {
    static const char *const CHUNKS[] = {OPENAI_WHOLE};
    forebay_provider_handle_answer whole;
    forebay_provider_models_answer models = SPISOR_INIT(forebay_provider_models_answer);
    open_active_host();
    world_script(&host.world, 200, CHUNKS, 1);
    CHECK(world_handle(&host.world, "open/small", 0, 1, &whole) == SPISOR_OK);
    CHECK(host.provided->models(host.provided->context, &models, NULL) == SPISOR_OK);
    deactivated();
    CHECK(strcmp(whole.response->content[0].text, "Hi there") == 0 && models.provider.model_count == 3);
    world_release(&host.world, &whole);
    host.provided->release_models_answer(host.provided->context, &models);
    world_close(&host.world);
}

static void a_stream_held_over_the_deactivation_is_ended_and_released_after_it(void) {
    read_reply reply;
    open_active_host();
    world_script(&host.world, 200, OPENAI_STREAM, 3);
    forebay_provider_stream *stream = open_stream(&host.world, "open/small", 7);
    deactivated();
    read_stream(&host.world, stream, &reply);
    CHECK(reply.ended == FOREBAY_PROVIDER_NEXT_FAILURE);
    CHECK(strcmp(reply.failure, "custom-provider: the request was cancelled") == 0);
    end_stream(&host.world, stream);
    world_close(&host.world);
}

typedef struct reading {
    forebay_provider_stream *stream;
    read_reply reply;
} reading;

static void read_on_thread(void *data) {
    reading *call = data;
    read_stream(&host.world, call->stream, &call->reply);
}

static void deactivation_ends_a_next_that_waits(void) {
    test_thread thread;
    open_active_host();
    world_script(&host.world, 200, OPENAI_STREAM, 2);
    host.world.http.script.hold_read = 1;
    reading call = {open_stream(&host.world, "open/small", 7), {0}};
    CHECK(start_test_thread(&thread, read_on_thread, &call));
    fake_wait_until_held(&host.world.http);
    deactivated();
    join_test_thread(&thread);
    CHECK(call.reply.ended == FOREBAY_PROVIDER_NEXT_FAILURE && strcmp(call.reply.text, "Hi there") == 0);
    end_stream(&host.world, call.stream);
    world_close(&host.world);
}

static void a_call_after_the_deactivation_is_answered_at_once(void) {
    forebay_provider_handle_answer answer;
    forebay_provider_models_answer models = SPISOR_INIT(forebay_provider_models_answer);
    weivel_c_operation_answer listed = WEIVEL_INIT(weivel_c_operation_answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    open_active_host();
    deactivated();
    int opened = host.world.http.opened;
    CHECK(world_handle(&host.world, "open/small", 0, 1, &answer) == SPISOR_OK);
    expect_thrown(&answer, "custom-provider was stopped");
    world_release(&host.world, &answer);
    CHECK(host.provided->models(host.provided->context, &models, &refusal) == SPISOR_REFUSED);
    CHECK(refusal.detail != NULL && strcmp(refusal.detail, "custom-provider was stopped") == 0);
    host.provided->release_refusal(host.provided->context, &refusal);
    CHECK(host.methods->operations[2]->call(host.methods->operations[2]->data, NULL, &listed) ==
          WEIVEL_C_STATUS_FAILED);
    CHECK(listed.reason != NULL && strcmp(listed.reason, "custom-provider was stopped") == 0);
    if (listed.release != NULL) {
        listed.release(listed.release_data, &listed);
    }
    world_cancel(&host.world, 1);
    CHECK(host.world.http.opened == opened);
    world_close(&host.world);
}

static void a_later_activation_serves_beside_the_ended_one(void) {
    const char *reason = NULL;
    open_active_host();
    const forebay_provider_definition *ended = host.provided;
    deactivated();
    CHECK(activated(&reason) == WEIVEL_C_ENTRY_DONE && host.provided != ended);
    host.world.definition = host.provided;
    expect_served(&host.world, "open/small", OPENAI_WHOLE);
    deactivated();
    world_close(&host.world);
}

static void an_activation_whose_methods_are_refused_fails_and_ends_what_it_provided(void) {
    const char *reason = NULL;
    forebay_provider_handle_answer answer;
    open_host();
    host.refuse_methods = 1;
    CHECK(activated(&reason) == WEIVEL_C_ENTRY_FAILED && reason != NULL);
    host.world.definition = host.provided;
    CHECK(world_handle(&host.world, "open/small", 0, 1, &answer) == SPISOR_OK);
    expect_thrown(&answer, "custom-provider was stopped");
    world_release(&host.world, &answer);
    world_close(&host.world);
}

/** What an unload leaves is what the plugin was never deactivated from, so an active one still serves. */
static void unloading_frees_the_ended_activations_alone(void) {
    open_active_host();
    plugin_release_ended_activations();
    expect_served(&host.world, "open/small", OPENAI_WHOLE);
    deactivated();
    plugin_release_ended_activations();
    world_close(&host.world);
}

/** Whether the shape plugin.json declares for `endpoints` holds an endpoint with `members` beside the required ones. */
static int is_let_through_by_the_host(const char *members) {
    char setting[512];
    char place[128];
    spisor_shape_fault fault = {place, sizeof place, NULL, NULL};
    char *text = check_read_text(CUSTOM_PROVIDER_MANIFEST_PATH);
    cJSON *manifest = cJSON_Parse(text);
    const cJSON *declared = cJSON_GetObjectItem(cJSON_GetObjectItem(manifest, "settings"), "endpoints");
    snprintf(setting, sizeof setting,
             "[{\"id\": \"a\", \"baseUrl\": \"https://a.example\", \"format\": \"openai\", %s}]", members);
    cJSON *value = cJSON_Parse(setting);
    int holds = value != NULL && spisor_shape_holds(cJSON_GetObjectItem(declared, "shape"), value, &fault);
    cJSON_Delete(value);
    cJSON_Delete(manifest);
    free(text);
    return holds;
}

static void the_host_lets_a_model_through_as_an_id_and_with_its_size(void) {
    CHECK(is_let_through_by_the_host("\"models\": [\"small\"]"));
    CHECK(is_let_through_by_the_host("\"context\": 32768, \"models\": [\"small\", {\"id\": \"b\", \"output\": 1}]"));
    CHECK(!is_let_through_by_the_host("\"context\": \"32768\", \"models\": [\"small\"]"));
    CHECK(is_let_through_by_the_host("\"efforts\": [\"low\"], \"models\": [{\"id\": \"b\", \"efforts\": [\"high\"]}]"));
    CHECK(!is_let_through_by_the_host("\"efforts\": \"low\", \"models\": [\"small\"]"));
    CHECK(is_let_through_by_the_host("\"service\": \"quark\", \"headers\": [{\"name\": \"a\", \"value\": \"b\"}, "
                                     "{\"name\": \"c\", \"from\": [\"d\"]}]"));
    CHECK(!is_let_through_by_the_host("\"headers\": [{\"value\": \"b\"}]"));
}

int main(void) {
    spisor_json_use_library_allocator();
    the_host_lets_a_model_through_as_an_id_and_with_its_size();
    serves_through_what_it_provides();
    its_lines_go_to_the_log_the_host_keeps();
    its_lines_are_one_line_and_none_follows_the_deactivation();
    fails_to_activate_naming_what_the_host_lacks("http", "no http");
    fails_to_activate_naming_what_the_host_lacks("weivel.secrets", "no secrets");
    fails_to_activate_naming_what_the_host_lacks("weivel.config", "no config");
    fails_to_activate_naming_what_the_host_lacks("weivel.paths", "no folder");
    fails_to_activate_naming_what_the_host_lacks("weivel.log", "no log");
    fails_to_activate_naming_what_the_host_lacks("accounts", "forebay-library must be installed");
    fails_to_activate_naming_what_the_host_lacks("gemini", "forebay-library must be installed");
    fails_to_activate_naming_what_the_host_lacks("responses", "forebay-library must be installed");
    fails_to_activate_on_a_http_that_cannot_tell_what_travels_in_clear();
    deactivation_ends_a_handle_that_waits();
    deactivation_ends_a_next_that_waits();
    a_handle_racing_the_deactivation_always_answers();
    answers_held_over_the_deactivation_are_released_after_it();
    a_stream_held_over_the_deactivation_is_ended_and_released_after_it();
    a_call_after_the_deactivation_is_answered_at_once();
    a_later_activation_serves_beside_the_ended_one();
    an_activation_whose_methods_are_refused_fails_and_ends_what_it_provided();
    unloading_frees_the_ended_activations_alone();
    return check_summary("plugin_test");
}
