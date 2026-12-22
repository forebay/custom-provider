/**
 * @file
 * The methods of `custom-provider:keys`, which the manifest's actions call, and what they change for the next request.
 */

#include "answers.h"

#include "plugin_keys.h"

/** Calls the method `name` with the texts `endpoint` and `key`, either NULL to leave it out. */
static weivel_c_status called(plugin_keys *keys, const char *name, const char *endpoint, const char *key,
                              weivel_c_operation_answer *answer) {
    weivel_standard_entry entries[2];
    weivel_standard_value arguments;
    weivel_c_operation_answer empty = WEIVEL_INIT(weivel_c_operation_answer);
    const char *names[] = {"endpoint", "key"};
    const char *texts[] = {endpoint, key};
    memset(entries, 0, sizeof entries);
    memset(&arguments, 0, sizeof arguments);
    arguments.kind = WEIVEL_STANDARD_VALUE_RECORD;
    arguments.entries = entries;
    for (size_t index = 0; index < 2; index++) {
        if (texts[index] != NULL) {
            weivel_standard_entry *entry = &entries[arguments.count++];
            entry->key = names[index];
            entry->key_length = strlen(names[index]);
            entry->value.kind = WEIVEL_STANDARD_VALUE_TEXT;
            entry->value.text = texts[index];
            entry->value.length = strlen(texts[index]);
        }
    }
    *answer = empty;
    for (size_t index = 0; index < PLUGIN_KEYS_COUNT; index++) {
        if (strcmp(keys->operations[index].name, name) == 0) {
            return keys->operations[index].call(keys->operations[index].data, &arguments, answer);
        }
    }
    return WEIVEL_C_STATUS_NONE;
}

static void finished(weivel_c_operation_answer *answer) {
    if (answer->release != NULL) {
        answer->release(answer->release_data, answer);
    }
}

/** Expects the call to succeed with exactly the JSON `expected`. */
static void expect_answered(weivel_c_status status, weivel_c_operation_answer *answer, const char *expected) {
    cJSON *result = NULL;
    cJSON *wanted = cJSON_Parse(expected);
    CHECK(wanted != NULL);
    if (status == WEIVEL_C_STATUS_OK) {
        CHECK(spisor_json_of_value((const spisor_value *)&answer->result, &result) == SPISOR_OK);
    }
    if (!json_equal(result, wanted)) {
        char *got = result == NULL ? NULL : cJSON_PrintUnformatted(result);
        check_fail(expected, "answered %d: %s", (int)status, got != NULL ? got : answer->reason);
        cJSON_free(got);
    }
    cJSON_Delete(wanted);
    cJSON_Delete(result);
    finished(answer);
}

static void expect_failed(weivel_c_status status, weivel_c_operation_answer *answer, const char *part) {
    if (status != WEIVEL_C_STATUS_FAILED || answer->reason == NULL || strstr(answer->reason, part) == NULL) {
        check_fail(part, "answered %d: %s", (int)status, answer->reason == NULL ? "(no reason)" : answer->reason);
    }
    CHECK(answer->reason == NULL || strstr(answer->reason, "typed") == NULL);
    finished(answer);
}

static void a_key_is_set_used_and_removed(void) {
    provider_world world;
    plugin_keys keys;
    weivel_c_operation_answer answer;
    world_open(&world);
    plugin_keys_describe(&keys, world.provider);
    expect_answered(called(&keys, "set", "open", "fresh-key-1", &answer), &answer,
                    "{\"endpoint\": \"open\", \"hasKey\": true}");
    CHECK(strcmp(world_secret_named(&world, "endpoint.open.key")->value, "https://open.example fresh-key-1") == 0);
    expect_served(&world, "open/small", OPENAI_WHOLE);
    CHECK(strcmp(world.http.secret_line, "Authorization: Bearer fresh-key-1") == 0);
    expect_answered(called(&keys, "remove", "open", NULL, &answer), &answer,
                    "{\"endpoint\": \"open\", \"hasKey\": false}");
    CHECK(world_secret_named(&world, "endpoint.open.key") == NULL);
    expect_answered(called(&keys, "remove", "deleted-endpoint", NULL, &answer), &answer,
                    "{\"endpoint\": \"deleted-endpoint\", \"hasKey\": false}");
    world_close(&world);
}

/** Lays one endpoint, `open` at `base_url`, over the endpoints setting. */
static void move_open_to(provider_world *world, const char *base_url) {
    char settings[512];
    snprintf(settings, sizeof settings,
             "{\"endpoints\": [{\"id\": \"open\", \"baseUrl\": \"%s\", \"format\": \"openai\", "
             "\"models\": [\"small\"]}]}",
             base_url);
    world_set(world, settings);
}

static void a_key_is_for_the_origin_it_was_set_for(void) {
    provider_world world;
    plugin_keys keys;
    weivel_c_operation_answer answer;
    forebay_provider_handle_answer refused;
    world_open(&world);
    plugin_keys_describe(&keys, world.provider);
    CHECK(called(&keys, "set", "open", "fresh-key-1", &answer) == WEIVEL_C_STATUS_OK);
    finished(&answer);
    move_open_to(&world, "https://OPEN.example:443/other/path");
    expect_served(&world, "open/small", OPENAI_WHOLE);
    static const char *const OTHERS[] = {"https://other.example/v1", "https://open.example:8443/v1",
                                         "https://open.example.evil/v1", "http://localhost/v1"};
    for (size_t index = 0; index < sizeof OTHERS / sizeof OTHERS[0]; index++) {
        int opened = world.http.opened;
        move_open_to(&world, OTHERS[index]);
        CHECK(world_handle(&world, "open/small", 0, 1, &refused) == SPISOR_OK);
        expect_own_failure(&refused, 401, "FOREBAY_REPLY_API_ERROR", "set-key action");
        CHECK(world.http.opened == opened);
        world_release(&world, &refused);
    }
    weivel_c_status listed = called(&keys, "list", NULL, NULL, &answer);
    expect_answered(listed, &answer,
                    "{\"endpoints\": [{\"id\": \"open\", \"hasKey\": false, \"label\": \"\", "
                    "\"baseUrl\": \"http://localhost/v1\", \"format\": \"openai\", \"models\": [\"small\"]}]}");
    CHECK(called(&keys, "set", "open", "fresh-key-2", &answer) == WEIVEL_C_STATUS_OK);
    finished(&answer);
    expect_served(&world, "open/small", OPENAI_WHOLE);
    CHECK(strcmp(world.http.secret_line, "Authorization: Bearer fresh-key-2") == 0);
    world_close(&world);
}

static void ask_for_the_models(provider_world *world) {
    forebay_provider_models_answer catalog = SPISOR_INIT(forebay_provider_models_answer);
    CHECK(world->definition->models(world->definition->context, &catalog, NULL) == SPISOR_OK);
    world->definition->release_models_answer(world->definition->context, &catalog);
}

#define OPEN_ALONE                                                                                                 \
    "{\"id\": \"open\", \"baseUrl\": \"https://open.example\", \"format\": \"openai\", \"models\": [\"small\"]}"
#define OPEN_ALONE_LISTED                                                                                          \
    "{\"endpoints\": [{\"id\": \"open\", \"hasKey\": true, \"label\": \"\", \"baseUrl\": \"https://open.example\", "  \
    "\"format\": \"openai\", \"models\": [\"small\"]}]"

static void set_a_key(plugin_keys *keys, const char *endpoint) {
    weivel_c_operation_answer answer;
    CHECK(called(keys, "set", endpoint, "fresh-key-1", &answer) == WEIVEL_C_STATUS_OK);
    finished(&answer);
}

/** The endpoints may be gone from one application's settings alone, or from a file that is damaged for a while. */
static void a_key_without_an_endpoint_stays_until_it_is_removed(void) {
    provider_world world;
    plugin_keys keys;
    weivel_c_operation_answer answer;
    world_open(&world);
    plugin_keys_describe(&keys, world.provider);
    set_a_key(&keys, "open");
    set_a_key(&keys, "ant");
    world_set(&world, "{\"endpoints\": []}");
    ask_for_the_models(&world);
    expect_answered(called(&keys, "list", NULL, NULL, &answer), &answer,
                    "{\"endpoints\": [], \"keysWithoutEndpoint\": [\"open\", \"ant\"]}");
    world_set(&world, "{\"endpoints\": [" OPEN_ALONE "]}");
    ask_for_the_models(&world);
    expect_answered(called(&keys, "list", NULL, NULL, &answer), &answer,
                    OPEN_ALONE_LISTED ", \"keysWithoutEndpoint\": [\"ant\"]}");
    CHECK(world.log[0] == '\0');
    world_set(&world, WORLD_ENDPOINTS);
    expect_served(&world, "ant/opus", ANTHROPIC_WHOLE);
    CHECK(strcmp(world.http.secret_line, "x-api-key: fresh-key-1") == 0);
    world_set(&world, "{\"endpoints\": [" OPEN_ALONE "]}");
    expect_answered(called(&keys, "remove", "ant", NULL, &answer), &answer,
                    "{\"endpoint\": \"ant\", \"hasKey\": false}");
    CHECK(world_secret_named(&world, "endpoint.ant.key") == NULL);
    expect_answered(called(&keys, "list", NULL, NULL, &answer), &answer, OPEN_ALONE_LISTED "}");
    world_close(&world);
}

/** Windows reads one secret for both spellings, so the removal of the listed one would take the endpoint's own key. */
static void a_key_is_not_listed_for_an_id_an_endpoint_spells_in_another_case(void) {
    provider_world world;
    plugin_keys keys;
    weivel_c_operation_answer answer;
    world_open(&world);
    plugin_keys_describe(&keys, world.provider);
    set_a_key(&keys, "ant");
    world_set(&world, "{\"endpoints\": [{\"id\": \"ANT\", \"baseUrl\": \"https://ant.example\", \"format\": \"openai\", "
                      "\"models\": [\"small\"]}]}");
    expect_answered(called(&keys, "list", NULL, NULL, &answer), &answer,
                    "{\"endpoints\": [{\"id\": \"ANT\", \"hasKey\": false, \"label\": \"\", \"baseUrl\": "
                    "\"https://ant.example\", \"format\": \"openai\", \"models\": [\"small\"]}]}");
    world_close(&world);
}

static void a_noted_key_that_is_not_there_is_not_listed(void) {
    provider_world world;
    plugin_keys keys;
    weivel_c_operation_answer answer;
    world_open(&world);
    plugin_keys_describe(&keys, world.provider);
    set_a_key(&keys, "ant");
    CHECK(world_remove_secret(&world, "endpoint.ant.key", NULL) == WEIVEL_STATUS_OK);
    world_set(&world, "{\"endpoints\": []}");
    expect_answered(called(&keys, "list", NULL, NULL, &answer), &answer, "{\"endpoints\": []}");
    world_close(&world);
}

static void a_fresh_key_starts_without_the_old_one_s_cooldown(void) {
    provider_world world;
    plugin_keys keys;
    weivel_c_operation_answer answer;
    forebay_provider_handle_answer limited;
    world_open(&world);
    plugin_keys_describe(&keys, world.provider);
    world_script(&world, 429, NULL, 0);
    CHECK(world_handle(&world, "open/small", 0, 1, &limited) == SPISOR_OK);
    world_release(&world, &limited);
    CHECK(world_handle(&world, "open/small", 0, 1, &limited) == SPISOR_OK);
    expect_own_failure(&limited, 429, "FOREBAY_REPLY_RATE_LIMITED", "cooling down");
    world_release(&world, &limited);
    CHECK(called(&keys, "set", "open", "fresh-key-1", &answer) == WEIVEL_C_STATUS_OK);
    finished(&answer);
    expect_served(&world, "open/small", OPENAI_WHOLE);
    world_close(&world);
}

static void refuses_a_key_it_cannot_use_without_naming_it(void) {
    provider_world world;
    plugin_keys keys;
    weivel_c_operation_answer answer;
    world_open(&world);
    plugin_keys_describe(&keys, world.provider);
    expect_failed(called(&keys, "set", "ghost", "typed-key", &answer), &answer, "holds no endpoint called ghost");
    expect_failed(called(&keys, "set", "broken", "typed-key", &answer), &answer, "at least one model id");
    expect_failed(called(&keys, "set", "open", "typed key", &answer), &answer, "other than visible ASCII");
    expect_failed(called(&keys, "set", "open", "typed\r\nx: 1", &answer), &answer, "other than visible ASCII");
    expect_failed(called(&keys, "set", "open", "", &answer), &answer, "the key is empty");
    expect_failed(called(&keys, "set", "open", NULL, &answer), &answer, "needs an endpoint and a key");
    expect_failed(called(&keys, "remove", "../open", NULL, &answer), &answer, "needs an endpoint's id");
    expect_failed(called(&keys, "remove", NULL, NULL, &answer), &answer, "needs an endpoint's id");
    world.refuse_secrets = "the secrets file is locked";
    expect_failed(called(&keys, "set", "open", "typed-key", &answer), &answer, "the secrets file is locked");
    expect_failed(called(&keys, "list", NULL, NULL, &answer), &answer, "the secrets file is locked");
    world.refuse_secrets = NULL;
    CHECK(strcmp(world_secret_named(&world, "endpoint.open.key")->value, "https://open.example " WORLD_KEY) == 0);
    world_close(&world);
}

static void lists_each_endpoint_its_key_and_why_one_is_skipped(void) {
    provider_world world;
    plugin_keys keys;
    weivel_c_operation_answer answer;
    world_open(&world);
    plugin_keys_describe(&keys, world.provider);
    world_set(&world, "{\"endpoints\": ["
                      "{\"id\": \"open\", \"label\": \"Open\", \"baseUrl\": \"https://open.example/v1\", "
                      "\"format\": \"openai\", \"models\": [\"small\"]}, "
                      "{\"id\": \"new\", \"baseUrl\": \"http://localhost:1/v1\", \"format\": \"gemini\", "
                      "\"models\": [\"a\", \"b\"]}, "
                      "{\"id\": \"typed\", \"baseUrl\": \"https://me:pass@a.example\", \"format\": \"openai\", "
                      "\"models\": [\"a\"]}, "
                      "{\"baseUrl\": \"https://a.example\"}]}");
    expect_answered(called(&keys, "list", NULL, NULL, &answer), &answer,
                    "{\"endpoints\": ["
                    "{\"id\": \"open\", \"hasKey\": true, \"label\": \"Open\", \"baseUrl\": \"https://open.example/v1\", "
                    "\"format\": \"openai\", \"models\": [\"small\"]}, "
                    "{\"id\": \"new\", \"hasKey\": false, \"label\": \"\", \"baseUrl\": \"http://localhost:1/v1\", "
                    "\"format\": \"gemini\", \"models\": [\"a\", \"b\"]}, "
                    "{\"id\": \"typed\", \"hasKey\": false, \"problem\": \"base URL may not carry a user name or a "
                    "password: the key is set with the set-key action\"}, "
                    "{\"id\": \"\", \"hasKey\": false, \"problem\": \"endpoint id is required\"}]}");
    world_close(&world);
}

static void lists_the_numbers_a_default_stands_in_for(void) {
    provider_world world;
    plugin_keys keys;
    weivel_c_operation_answer answer;
    world_open(&world);
    plugin_keys_describe(&keys, world.provider);
    world_set(&world, "{\"endpoints\": [], \"idle_seconds\": -1}");
    expect_answered(called(&keys, "list", NULL, NULL, &answer), &answer,
                    "{\"endpoints\": [], \"problems\": [\"the idle_seconds setting of custom-provider must be a number "
                    "from 1 to 86400, so its default 600 stands in\"]}");
    world_close(&world);
}

int main(void) {
    spisor_json_use_library_allocator();
    a_key_is_set_used_and_removed();
    a_key_is_for_the_origin_it_was_set_for();
    a_key_without_an_endpoint_stays_until_it_is_removed();
    a_key_is_not_listed_for_an_id_an_endpoint_spells_in_another_case();
    a_noted_key_that_is_not_there_is_not_listed();
    a_fresh_key_starts_without_the_old_one_s_cooldown();
    refuses_a_key_it_cannot_use_without_naming_it();
    lists_each_endpoint_its_key_and_why_one_is_skipped();
    lists_the_numbers_a_default_stands_in_for();
    return check_summary("keys_test");
}
