/**
 * @file
 * The methods of `custom-connector:keys`, which the manifest's actions call, and what they change for the next request.
 */

#include "answers.h"

#include "pause.h"
#include "plugin_keys.h"

static int is_true(const void *data) {
    (void)data;
    return 1;
}

#define KEY_THERE_SAID "\"credential\": \"key\""
#define KEY_SAVED "\"state\": \"ready\", \"said\": \"key saved\", " KEY_THERE_SAID
#define NO_KEY "\"state\": \"problem\", \"said\": \"no key saved for this address\", \"fix\": \"set its key\", \"credential\": \"missing\""
#define UNUSED_KEY(id)                                                                                               \
    "{\"id\": \"" id "\", \"label\": \"" id "\", \"state\": \"unused\", \"said\": \"a saved key no provider uses\", " \
    "\"fix\": \"add the provider again, or remove the key\", " KEY_THERE_SAID "}"

/** Calls the method `name` with the texts `provider` and `key`, either NULL to leave it out. */
static weivel_c_status called_with(plugin_keys *keys, const char *name, const char *provider, const char *base_url,
                                   const char *key, weivel_c_operation_answer *answer) {
    weivel_standard_entry entries[3];
    weivel_standard_value arguments;
    weivel_c_operation_answer empty = WEIVEL_INIT(weivel_c_operation_answer);
    const char *names[] = {"provider", "baseUrl", "key"};
    const char *texts[] = {provider, base_url, key};
    memset(entries, 0, sizeof entries);
    memset(&arguments, 0, sizeof arguments);
    arguments.kind = WEIVEL_STANDARD_VALUE_RECORD;
    arguments.entries = entries;
    for (size_t index = 0; index < 3; index++) {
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

static weivel_c_status called(plugin_keys *keys, const char *name, const char *provider, const char *key,
                              weivel_c_operation_answer *answer) {
    return called_with(keys, name, provider, NULL, key, answer);
}

static void expect_failed(weivel_c_status status, weivel_c_operation_answer *answer, const char *part) {
    if (status != WEIVEL_C_STATUS_FAILED || answer->reason == NULL || strstr(answer->reason, part) == NULL) {
        check_fail(part, "answered %d: %s", (int)status, answer->reason == NULL ? "(no reason)" : answer->reason);
    }
    CHECK(answer->reason == NULL || strstr(answer->reason, "typed") == NULL);
    finished(answer);
}

static void a_key_is_set_used_and_removed(void) {
    connector_world world;
    plugin_keys keys;
    weivel_c_operation_answer answer;
    world_open(&world);
    plugin_keys_describe(&keys, world.connector);
    expect_answered(called(&keys, "set", "open", "fresh-key-1", &answer), &answer,
                    "{\"provider\": \"open\", \"hasKey\": true}");
    CHECK(strcmp(world_secret_named(&world, "provider.open.key.1")->value, "https://open.example fresh-key-1") == 0);
    expect_served(&world, "open/small", OPENAI_WHOLE);
    CHECK(strcmp(world.http.secret_line, "Authorization: Bearer fresh-key-1") == 0);
    expect_answered(called(&keys, "remove", "open", NULL, &answer), &answer,
                    "{\"provider\": \"open\", \"hasKey\": false}");
    CHECK(world_secret_named(&world, "provider.open.key.1") == NULL);
    expect_answered(called(&keys, "remove", "deleted-provider", NULL, &answer), &answer,
                    "{\"provider\": \"deleted-provider\", \"hasKey\": false}");
    world_close(&world);
}

/** Lays one provider, `open` at `base_url`, over the providers setting. */
static void move_open_to(connector_world *world, const char *base_url) {
    char settings[512];
    snprintf(settings, sizeof settings,
             "{\"providers\": [{\"id\": \"open\", \"baseUrl\": \"%s\", \"format\": \"openai\", "
             "\"models\": [\"small\"]}]}",
             base_url);
    world_set(world, settings);
}

static void a_key_is_for_the_origin_it_was_set_for(void) {
    connector_world world;
    plugin_keys keys;
    weivel_c_operation_answer answer;
    forebay_connector_handle_answer refused;
    world_open(&world);
    plugin_keys_describe(&keys, world.connector);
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
                    "{\"provider\": \"custom-connector\", \"items\": [{\"id\": \"open\", \"label\": \"open\", " NO_KEY ", "
                    "\"baseUrl\": \"http://localhost/v1\", \"format\": \"openai\", \"models\": [\"small\"]}], "
                    "\"models\": [{\"id\": \"open/small\", \"name\": \"open / small\", \"item\": \"open\"}]}");
    CHECK(called(&keys, "set", "open", "fresh-key-2", &answer) == WEIVEL_C_STATUS_OK);
    finished(&answer);
    expect_served(&world, "open/small", OPENAI_WHOLE);
    CHECK(strcmp(world.http.secret_line, "Authorization: Bearer fresh-key-2") == 0);
    world_close(&world);
}

static void ask_for_the_models(connector_world *world) {
    forebay_connector_models_answer catalog = SPISOR_INIT(forebay_connector_models_answer);
    CHECK(world->definition->models(world->definition->context, &catalog, NULL) == SPISOR_OK);
    world->definition->release_models_answer(world->definition->context, &catalog);
}

#define OPEN_ALONE                                                                                                 \
    "{\"id\": \"open\", \"baseUrl\": \"https://open.example\", \"format\": \"openai\", \"models\": [\"small\"]}"
#define OPEN_ALONE_LISTED                                                                                          \
    "{\"id\": \"open\", \"label\": \"open\", " KEY_SAVED ", \"baseUrl\": \"https://open.example\", "              \
    "\"format\": \"openai\", \"models\": [\"small\"]}"
#define OPEN_ALONE_MODEL_LIST "\"models\": [{\"id\": \"open/small\", \"name\": \"open / small\", \"item\": \"open\"}]"
#define OPEN_ALONE_MODELS OPEN_ALONE_MODEL_LIST "}"
#define LISTED "{\"provider\": \"custom-connector\", \"items\": ["

static void set_a_key(plugin_keys *keys, const char *provider) {
    weivel_c_operation_answer answer;
    CHECK(called(keys, "set", provider, "fresh-key-1", &answer) == WEIVEL_C_STATUS_OK);
    finished(&answer);
}

/** The providers may be gone from one application's settings alone, or from a file that is damaged for a while. */
static void a_key_without_an_provider_stays_until_it_is_removed(void) {
    connector_world world;
    plugin_keys keys;
    weivel_c_operation_answer answer;
    world_open(&world);
    plugin_keys_describe(&keys, world.connector);
    set_a_key(&keys, "open");
    set_a_key(&keys, "ant");
    world_set(&world, "{\"providers\": []}");
    ask_for_the_models(&world);
    expect_answered(called(&keys, "list", NULL, NULL, &answer), &answer,
                    LISTED UNUSED_KEY("open") ", " UNUSED_KEY("ant") "], \"models\": []}");
    world_set(&world, "{\"providers\": [" OPEN_ALONE "]}");
    ask_for_the_models(&world);
    expect_answered(called(&keys, "list", NULL, NULL, &answer), &answer,
                    LISTED OPEN_ALONE_LISTED ", " UNUSED_KEY("ant") "], " OPEN_ALONE_MODELS);
    CHECK(world.log[0] == '\0');
    world_set(&world, WORLD_PROVIDERS);
    expect_served(&world, "ant/opus", ANTHROPIC_WHOLE);
    CHECK(strcmp(world.http.secret_line, "x-api-key: fresh-key-1") == 0);
    world_set(&world, "{\"providers\": [" OPEN_ALONE "]}");
    expect_answered(called(&keys, "remove", "ant", NULL, &answer), &answer,
                    "{\"provider\": \"ant\", \"hasKey\": false}");
    CHECK(world_secret_named(&world, "provider.ant.key.1") == NULL);
    expect_answered(called(&keys, "list", NULL, NULL, &answer), &answer,
                    LISTED OPEN_ALONE_LISTED "], " OPEN_ALONE_MODELS);
    world_close(&world);
}

/** Windows reads one secret for both spellings, so the removal of the listed one would take the provider's own key. */
static void a_key_is_not_listed_for_an_id_an_provider_spells_in_another_case(void) {
    connector_world world;
    plugin_keys keys;
    weivel_c_operation_answer answer;
    world_open(&world);
    plugin_keys_describe(&keys, world.connector);
    set_a_key(&keys, "ant");
    world_set(&world, "{\"providers\": [{\"id\": \"ANT\", \"baseUrl\": \"https://ant.example\", \"format\": \"openai\", "
                      "\"models\": [\"small\"]}]}");
    expect_answered(called(&keys, "list", NULL, NULL, &answer), &answer,
                    LISTED "{\"id\": \"ANT\", \"label\": \"ANT\", " NO_KEY ", \"baseUrl\": "
                    "\"https://ant.example\", \"format\": \"openai\", \"models\": [\"small\"]}], "
                    "\"models\": [{\"id\": \"ANT/small\", \"name\": \"ANT / small\", \"item\": \"ANT\"}]}");
    world_close(&world);
}

static void a_noted_key_that_is_not_there_is_not_listed(void) {
    connector_world world;
    plugin_keys keys;
    weivel_c_operation_answer answer;
    world_open(&world);
    plugin_keys_describe(&keys, world.connector);
    set_a_key(&keys, "ant");
    CHECK(world_remove_secret(&world, "provider.ant.key.1", NULL) == WEIVEL_STATUS_OK);
    world_set(&world, "{\"providers\": []}");
    expect_answered(called(&keys, "list", NULL, NULL, &answer), &answer, LISTED "], \"models\": []}");
    world_close(&world);
}

static void a_fresh_key_starts_without_the_old_one_s_cooldown(void) {
    connector_world world;
    plugin_keys keys;
    weivel_c_operation_answer answer;
    forebay_connector_handle_answer limited;
    world_open(&world);
    plugin_keys_describe(&keys, world.connector);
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

#define PAUSES_TO_WAIT 200

/** Another process that sets a new key right after a request read the cooldown of the old one. */
typedef struct key_setter {
    connector_world *world;
    plugin_keys keys;
    test_thread thread;
    spisor_mutex lock;
    int reads;
    int started;
    int done;
    forebay_accounts_definition accounts;
} key_setter;

static void set_on_thread(void *data) {
    key_setter *setter = data;
    set_a_key(&setter->keys, "open");
    spisor_mutex_lock(&setter->lock);
    setter->done = 1;
    spisor_mutex_unlock(&setter->lock);
}

static int is_done(key_setter *setter) {
    spisor_mutex_lock(&setter->lock);
    int done = setter->done;
    spisor_mutex_unlock(&setter->lock);
    return done;
}

/**
 * The accounts' own list, which a request reads once to choose an account and once to claim it. After the second the key is set,
 * given a while for it unless it has to wait.
 */
static spisor_status list_then_set(void *context, const forebay_accounts_list_argument *argument,
                                   forebay_accounts_list_answer *answer, spisor_refusal *refusal) {
    key_setter *setter = context;
    const forebay_accounts_definition *real = forebay_accounts_definition_of();
    spisor_status status = real->list(real->context, argument, answer, refusal);
    setter->reads += strstr(argument->store, "provider.open.json") != NULL ? 1 : 0;
    if (setter->reads == 2 && !setter->started) {
        setter->started = 1;
        CHECK(start_test_thread(&setter->thread, set_on_thread, setter));
        for (int pauses = 0; pauses < PAUSES_TO_WAIT && !is_done(setter); pauses++) {
            pause_briefly();
        }
    }
    return status;
}

static void limit_open(connector_world *world, const char *retry_after) {
    forebay_connector_handle_answer limited;
    world_script(world, 429, NULL, 0);
    world->http.script.header_names[0] = "retry-after";
    world->http.script.header_values[0] = retry_after;
    CHECK(world_handle(world, "open/small", 0, 1, &limited) == SPISOR_OK);
    world_release(world, &limited);
}

static void expect_the_new_key_serves(void *data) {
    connector_world *world = data;
    if (strstr(world_secret_named(world, "provider.open.key.1")->value, "fresh-key-1") != NULL) {
        expect_served(world, "open/small", OPENAI_WHOLE);
    }
}

/** What stands at the moment the new key is stored is what a set-key killed right then leaves. */
static void a_set_key_killed_once_the_key_is_stored_leaves_no_old_cooldown(void) {
    connector_world world;
    plugin_keys keys;
    world_open(&world);
    plugin_keys_describe(&keys, world.connector);
    limit_open(&world, "600");
    world.during_secrets = expect_the_new_key_serves;
    world.during_secrets_data = &world;
    set_a_key(&keys, "open");
    CHECK(strcmp(world.http.secret_line, "Authorization: Bearer fresh-key-1") == 0);
    world.during_secrets = NULL;
    world_close(&world);
}

static void a_fresh_key_set_while_a_request_reads_the_old_one_s_cooldown_starts_without_it(void) {
    connector_world world;
    static const spisor_mutex UNHELD = SPISOR_MUTEX_INIT;
    key_setter setter;
    forebay_connector_handle_answer cooling;
    world_open(&world);
    limit_open(&world, "2678400");
    memset(&setter, 0, sizeof setter);
    setter.world = &world;
    setter.lock = UNHELD;
    plugin_keys_describe(&setter.keys, world.connector);
    setter.accounts = *world.hooks.accounts.service;
    setter.accounts.context = &setter;
    setter.accounts.list = list_then_set;
    world.connector->hooks.accounts.service = &setter.accounts;
    CHECK(world_handle(&world, "open/small", 0, 1, &cooling) == SPISOR_OK);
    expect_own_failure(&cooling, 429, "FOREBAY_REPLY_RATE_LIMITED", "cooling down");
    world_release(&world, &cooling);
    CHECK(setter.started);
    join_test_thread(&setter.thread);
    expect_served(&world, "open/small", OPENAI_WHOLE);
    world_close(&world);
}

static void set_and_use_a_key(void *data) {
    connector_world *world = data;
    plugin_keys keys;
    plugin_keys_describe(&keys, world->connector);
    set_a_key(&keys, "open");
    expect_served(world, "open/small", OPENAI_WHOLE);
}

/** The limit is the old key's, whose request was already sent when the new one was set and used. */
static void a_fresh_key_does_not_cool_for_a_limit_of_the_old_one(void) {
    connector_world world;
    forebay_connector_handle_answer limited;
    world_open(&world);
    world_script(&world, 429, NULL, 0);
    world.http.script.header_names[0] = "retry-after";
    world.http.script.header_values[0] = "60";
    world.http.script.meanwhile = set_and_use_a_key;
    world.http.script.meanwhile_data = &world;
    CHECK(world_handle(&world, "open/small", 0, 1, &limited) == SPISOR_OK);
    expect_wait(&limited, 60000);
    world_release(&world, &limited);
    expect_served(&world, "open/small", OPENAI_WHOLE);
    world_close(&world);
}

/** Takes the lock of `open` as another process would, or answers NULL while one holds it. */
static patient_lock *take_lock_of_open(const connector_world *world) {
    static const lock_waiter AT_ONCE = {is_true, NULL};
    patient_lock *lock = NULL;
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    provider_accounts_lock(&world->hooks.accounts, "open", &AT_ONCE, &lock, &refusal);
    spisor_refusal_release(&refusal);
    return lock;
}

static void expect_a_free_lock(void *data) {
    patient_lock *lock = take_lock_of_open(data);
    CHECK(lock != NULL);
    patient_lock_release(lock);
}

/** The host may ask the user for a secret, and nobody else's request on the provider is to wait for the answer. */
static void the_secrets_are_never_used_under_the_lock(void) {
    connector_world world;
    plugin_keys keys;
    weivel_c_operation_answer answer;
    world_open(&world);
    plugin_keys_describe(&keys, world.connector);
    world.during_secrets = expect_a_free_lock;
    world.during_secrets_data = &world;
    set_a_key(&keys, "open");
    limit_open(&world, "60");
    CHECK(called(&keys, "remove", "open", NULL, &answer) == WEIVEL_C_STATUS_OK);
    finished(&answer);
    world_close(&world);
}

/** Replaces the key at the use of the secrets that `left` counts down to. */
typedef struct late_setter {
    connector_world *world;
    int left;
} late_setter;

static void set_when_due(void *data) {
    late_setter *setter = data;
    if (setter->left-- == 0) {
        plugin_keys keys;
        plugin_keys_describe(&keys, setter->world->connector);
        set_a_key(&keys, "open");
    }
}

/** At its first read of the key, before its claim, and at its second, after which its limit is recorded. */
static void a_key_replaced_right_after_a_request_read_the_old_one_does_not_cool_for_it(int read) {
    connector_world world;
    late_setter setter = {&world, read};
    world_open(&world);
    world.during_secrets = set_when_due;
    world.during_secrets_data = &setter;
    limit_open(&world, "60");
    CHECK(setter.left < 0);
    world.during_secrets = NULL;
    expect_served(&world, "open/small", OPENAI_WHOLE);
    CHECK(strcmp(world.http.secret_line, "Authorization: Bearer fresh-key-1") == 0);
    world_close(&world);
}

/** A call on a thread of its own, and whether it returned. */
typedef struct held_call {
    connector_world *world;
    void (*run)(struct held_call *call);
    test_thread thread;
    spisor_mutex lock;
    int done;
} held_call;

static void run_held(void *data) {
    held_call *call = data;
    call->run(call);
    spisor_mutex_lock(&call->lock);
    call->done = 1;
    spisor_mutex_unlock(&call->lock);
}

static int has_returned(held_call *call) {
    spisor_mutex_lock(&call->lock);
    int done = call->done;
    spisor_mutex_unlock(&call->lock);
    return done;
}

static void ask_until_cancelled(held_call *call) {
    forebay_connector_handle_answer answer;
    CHECK(world_handle(call->world, "open/small", 0, 7, &answer) == SPISOR_OK);
    if (answer.kind != FOREBAY_CONNECTOR_HANDLE_THROWN || strstr(answer.message, "cancelled") == NULL) {
        check_fail("a request cancelled at the lock", "answered %u: %s", answer.kind,
                   answer.message == NULL ? "(no message)" : answer.message);
    }
    world_release(call->world, &answer);
}

static void set_until_stopped(held_call *call) {
    plugin_keys keys;
    weivel_c_operation_answer answer;
    plugin_keys_describe(&keys, call->world->connector);
    expect_failed(called(&keys, "set", "open", "typed-key", &answer), &answer, "the call ended while another held");
}

static void cancel_the_request(connector_world *world) {
    world_cancel(world, 7);
}

static void deactivate(connector_world *world) {
    custom_connector_end(world->connector);
}

/** Has `run` wait for a lock another holds for good, and expects `end` to end it. */
static void expect_a_wait_ended_by(void (*run)(held_call *call), void (*end)(connector_world *world), const char *label) {
    static const spisor_mutex UNHELD = SPISOR_MUTEX_INIT;
    connector_world world;
    held_call call;
    memset(&call, 0, sizeof call);
    world_open(&world);
    call.world = &world;
    call.run = run;
    call.lock = UNHELD;
    patient_lock *held = take_lock_of_open(&world);
    CHECK(held != NULL && start_test_thread(&call.thread, run_held, &call));
    for (int pauses = 0; pauses < PAUSES_TO_WAIT; pauses++) {
        pause_briefly();
    }
    CHECK(!has_returned(&call));
    end(&world);
    for (int pauses = 0; pauses < 10 * PAUSES_TO_WAIT && !has_returned(&call); pauses++) {
        pause_briefly();
    }
    if (!has_returned(&call)) {
        check_fail(label, "the wait for the lock went on");
    }
    patient_lock_release(held);
    join_test_thread(&call.thread);
    CHECK(world.http.opened == 0);
    world_close(&world);
}

static void refuses_a_key_it_cannot_use_without_naming_it(void) {
    connector_world world;
    plugin_keys keys;
    weivel_c_operation_answer answer;
    world_open(&world);
    plugin_keys_describe(&keys, world.connector);
    expect_failed(called(&keys, "set", "ghost", "typed-key", &answer), &answer, "holds no provider called ghost");
    expect_failed(called(&keys, "set", "broken", "typed-key", &answer), &answer, "at least one model id");
    expect_failed(called(&keys, "set", "broken", "typed-key", &answer), &answer, "repair the providers setting");
    expect_failed(called_with(&keys, "set", "ghost", "https://open.example", "typed-key", &answer), &answer,
                  "correct it and send it again, since nothing was saved");
    expect_failed(called(&keys, "set", "open", "typed key", &answer), &answer, "other than visible ASCII");
    expect_failed(called(&keys, "set", "open", "typed\r\nx: 1", &answer), &answer, "other than visible ASCII");
    expect_failed(called(&keys, "set", "open", "", &answer), &answer, "the key is empty");
    expect_failed(called(&keys, "set", "open", NULL, &answer), &answer, "or write it to the command's standard input");
    expect_failed(called(&keys, "remove", "../open", NULL, &answer), &answer, "needs a provider's id");
    expect_failed(called(&keys, "remove", NULL, NULL, &answer), &answer, "needs a provider's id");
    world.refuse_secrets = "the secrets file is locked";
    expect_failed(called(&keys, "set", "open", "typed-key", &answer), &answer, "the secrets file is locked");
    world.refuse_secrets = NULL;
    CHECK(strcmp(world_secret_named(&world, "provider.open.key.1")->value, "https://open.example " WORLD_KEY) == 0);
    world_close(&world);
}

#define REPAIR "\"fix\": \"repair it in the providers setting, or remove it and add it again\""

static void lists_each_provider_its_key_and_why_one_is_skipped(void) {
    connector_world world;
    plugin_keys keys;
    weivel_c_operation_answer answer;
    world_open(&world);
    plugin_keys_describe(&keys, world.connector);
    world_set(&world, "{\"providers\": ["
                      "{\"id\": \"open\", \"label\": \"Open\", \"baseUrl\": \"https://open.example/v1\", "
                      "\"format\": \"openai\", \"models\": [\"small\"]}, "
                      "{\"id\": \"new\", \"baseUrl\": \"http://localhost:1/v1\", \"format\": \"gemini\", "
                      "\"context\": 32768, \"models\": [\"a\", {\"id\": \"b\", \"context\": 8192, \"output\": 512}]}, "
                      "{\"id\": \"typed\", \"baseUrl\": \"https://me:pass@a.example\", \"format\": \"openai\", "
                      "\"models\": [\"a\"]}, "
                      "{\"baseUrl\": \"https://a.example\"}]}");
    expect_answered(called(&keys, "list", NULL, NULL, &answer), &answer,
                    LISTED
                    "{\"id\": \"open\", \"label\": \"Open\", " KEY_SAVED ", \"baseUrl\": \"https://open.example/v1\", "
                    "\"format\": \"openai\", \"models\": [\"small\"]}, "
                    "{\"id\": \"new\", \"label\": \"new\", " NO_KEY ", \"baseUrl\": \"http://localhost:1/v1\", "
                    "\"format\": \"gemini\", \"models\": [{\"id\": \"a\", \"context\": 32768}, "
                    "{\"id\": \"b\", \"context\": 8192, \"output\": 512}]}, "
                    "{\"id\": \"typed\", \"label\": \"typed\", \"state\": \"problem\", \"said\": \"base URL may not carry a "
                    "user name or a password: the key is set with the set-key action\", " REPAIR "}, "
                    "{\"label\": \"a provider without an id\", \"state\": \"problem\", \"said\": \"provider id is "
                    "required\", " REPAIR "}], "
                    "\"models\": [{\"id\": \"open/small\", \"name\": \"Open / small\", \"item\": \"open\"}, "
                    "{\"id\": \"new/a\", \"name\": \"new / a\", \"item\": \"new\", \"context\": 32768}, {\"id\": \"new/b\", \"name\": \"new / b\", \"item\": \"new\", \"context\": 8192}]}");
    world_close(&world);
}

#define IN_CLEAR_WARNING "\"warning\": \"" FAKE_CLEAR_NOTE "\""

static void warns_of_an_provider_the_network_can_read_where_it_is_given_a_key_and_listed(void) {
    connector_world world;
    plugin_keys keys;
    weivel_c_operation_answer answer;
    world_open(&world);
    plugin_keys_describe(&keys, world.connector);
    world_set(&world, WORLD_IN_CLEAR);
    expect_answered(called(&keys, "set", "open", "fresh-key-1", &answer), &answer,
                    "{\"provider\": \"open\", \"hasKey\": true, " IN_CLEAR_WARNING "}");
    expect_answered(called(&keys, "set", "ant", "fresh-key-2", &answer), &answer,
                    "{\"provider\": \"ant\", \"hasKey\": true}");
    expect_answered(called(&keys, "list", NULL, NULL, &answer), &answer,
                    LISTED "{\"id\": \"open\", \"label\": \"open\", \"state\": \"ready\", \"said\": \"key saved. " FAKE_CLEAR_NOTE
                    "\", " KEY_THERE_SAID ", \"baseUrl\": \"http://192.168.0.2:8080/v1\", "
                    "\"format\": \"openai\", \"models\": [\"small\", \"large\"], " IN_CLEAR_WARNING "}, "
                    "{\"id\": \"ant\", \"label\": \"ant\", " KEY_SAVED ", \"baseUrl\": \"https://ant.example/v1\", "
                    "\"format\": \"anthropic\", \"models\": [\"opus\"]}], "
                    "\"models\": [{\"id\": \"open/small\", \"name\": \"open / small\", \"item\": \"open\"}, "
                    "{\"id\": \"open/large\", \"name\": \"open / large\", \"item\": \"open\"}, "
                    "{\"id\": \"ant/opus\", \"name\": \"ant / opus\", \"item\": \"ant\"}]}");
    world_close(&world);
}

static void lists_the_numbers_a_default_stands_in_for(void) {
    connector_world world;
    plugin_keys keys;
    weivel_c_operation_answer answer;
    world_open(&world);
    plugin_keys_describe(&keys, world.connector);
    world_set(&world, "{\"providers\": [], \"idle_seconds\": -1}");
    expect_answered(called(&keys, "list", NULL, NULL, &answer), &answer,
                    LISTED "], \"models\": [], \"problems\": [\"the idle_seconds setting of custom-connector must be a number "
                    "from 1 to 86400, so its default 600 stands in\"]}");
    world_close(&world);
}

/** The one provider's item as `list` answers it, freed by the caller. */
static cJSON *listed_item(plugin_keys *keys, const char *id) {
    weivel_c_operation_answer answer;
    cJSON *result = NULL;
    cJSON *found = NULL;
    CHECK(called(keys, "list", NULL, NULL, &answer) == WEIVEL_C_STATUS_OK);
    CHECK(spisor_json_of_value((const spisor_value *)&answer.result, &result) == SPISOR_OK);
    const cJSON *item;
    cJSON_ArrayForEach(item, cJSON_GetObjectItemCaseSensitive(result, "items")) {
        const char *listed = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(item, "id"));
        if (listed != NULL && strcmp(listed, id) == 0) {
            found = cJSON_Duplicate(item, 1);
        }
    }
    cJSON_Delete(result);
    finished(&answer);
    CHECK(found != NULL);
    return found;
}

static void expect_state(plugin_keys *keys, const char *state, const char *said) {
    cJSON *item = listed_item(keys, "open");
    const char *told = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(item, "state"));
    const char *text = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(item, "said"));
    if (told == NULL || strcmp(told, state) != 0 || (said != NULL && (text == NULL || strcmp(text, said) != 0))) {
        check_fail(state, "listed %s: %s", told == NULL ? "(none)" : told, text == NULL ? "(nothing)" : text);
    }
    cJSON_Delete(item);
}

static void a_limited_provider_is_listed_with_when_it_frees(void) {
    connector_world world;
    plugin_keys keys;
    world_open(&world);
    plugin_keys_describe(&keys, world.connector);
    expect_state(&keys, "ready", "key saved");
    limit_open(&world, "600");
    expect_state(&keys, "limited", NULL);
    cJSON *item = listed_item(&keys, "open");
    double until = cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(item, "until"));
    CHECK(until == world_clock + 600000);
    cJSON_Delete(item);
    world_clock += 600001;
    expect_state(&keys, "ready", "key saved");
    world_close(&world);
}

/** The refusal outlasts the moment its key cools, until a request the provider did not refuse. */
static void a_refused_key_is_listed_as_refused_until_a_request_goes_through(void) {
    connector_world world;
    plugin_keys keys;
    forebay_connector_handle_answer refused;
    world_open(&world);
    plugin_keys_describe(&keys, world.connector);
    world_script(&world, 401, NULL, 0);
    CHECK(world_handle(&world, "open/small", 0, 1, &refused) == SPISOR_OK);
    world_release(&world, &refused);
    expect_state(&keys, "problem", "the key was refused with 401");
    world_clock += 60000;
    expect_state(&keys, "problem", "the key was refused with 401");
    expect_served(&world, "open/small", OPENAI_WHOLE);
    expect_state(&keys, "ready", "key saved");
    world_close(&world);
}

#define LOCKED "the secrets file is locked"
#define KEYS_UNREAD "its keys could not be read: " LOCKED

/** Expects `open` to stand as `state` for the reason its keys cannot be read, saying nothing of them. */
static void expect_unread(plugin_keys *keys, const char *state, const char *said) {
    cJSON *item = listed_item(keys, "open");
    expect_state(keys, state, said);
    CHECK(cJSON_HasObjectItem(item, "fix"));
    CHECK(!cJSON_HasObjectItem(item, "credential"));
    CHECK(!cJSON_HasObjectItem(item, "accounts"));
    cJSON_Delete(item);
}

static void expect_key_there(plugin_keys *keys, const char *id) {
    cJSON *item = listed_item(keys, id);
    CHECK(strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(item, "state")), "ready") == 0);
    CHECK(strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(item, "credential")), "key") == 0);
    cJSON_Delete(item);
}

/** Once with the whole store locked and once with one secret of it, beside which the others are listed as ever. */
static void a_provider_whose_keys_cannot_be_read_is_listed_with_the_reason(void) {
    static const char *const REFUSED[] = {NULL, "provider.open.key.1"};
    for (size_t index = 0; index < sizeof REFUSED / sizeof *REFUSED; index++) {
        connector_world world;
        plugin_keys keys;
        weivel_c_operation_answer answer;
        world_open(&world);
        plugin_keys_describe(&keys, world.connector);
        set_a_key(&keys, "ant");
        world.refuse_secrets = LOCKED;
        world.refused_secret = REFUSED[index];
        expect_unread(&keys, "problem", KEYS_UNREAD);
        expect_answered(called(&keys, "pause", "open", NULL, &answer), &answer, "{\"provider\": \"open\"}");
        expect_unread(&keys, "paused", "paused; " KEYS_UNREAD);
        if (REFUSED[index] != NULL) {
            expect_key_there(&keys, "ant");
        }
        world.refuse_secrets = NULL;
        expect_state(&keys, "paused", "paused");
        world_close(&world);
    }
}

static void a_kept_key_that_cannot_be_read_hides_no_provider(void) {
    connector_world world;
    plugin_keys keys;
    weivel_c_operation_answer answer;
    world_open(&world);
    plugin_keys_describe(&keys, world.connector);
    set_a_key(&keys, "ant");
    set_a_key(&keys, "gem");
    world_set(&world, "{\"providers\": [" OPEN_ALONE "]}");
    world.refuse_secrets = LOCKED;
    world.refused_secret = "provider.ant.key.1";
    expect_answered(called(&keys, "list", NULL, NULL, &answer), &answer,
                    LISTED OPEN_ALONE_LISTED ", " UNUSED_KEY("gem") "], " OPEN_ALONE_MODEL_LIST
                    ", \"problems\": [\"a key no provider uses may be saved, which could not be read: " LOCKED "\"]}");
    world_close(&world);
}

static void a_paused_provider_sends_nothing_until_it_is_resumed(void) {
    connector_world world;
    plugin_keys keys;
    weivel_c_operation_answer answer;
    forebay_connector_handle_answer paused;
    world_open(&world);
    plugin_keys_describe(&keys, world.connector);
    expect_answered(called(&keys, "pause", "open", NULL, &answer), &answer, "{\"provider\": \"open\"}");
    expect_state(&keys, "paused", "paused");
    set_a_key(&keys, "open");
    expect_state(&keys, "paused", "paused");
    int opened = world.http.opened;
    CHECK(world_handle(&world, "open/small", 0, 1, &paused) == SPISOR_OK);
    expect_own_failure(&paused, 503, "FOREBAY_REPLY_PROVIDER_FAILURE", "is paused");
    world_release(&world, &paused);
    CHECK(world.http.opened == opened);
    expect_answered(called(&keys, "resume", "open", NULL, &answer), &answer, "{\"provider\": \"open\"}");
    expect_state(&keys, "ready", "key saved");
    expect_served(&world, "open/small", OPENAI_WHOLE);
    expect_failed(called(&keys, "pause", "ghost", NULL, &answer), &answer, "holds no provider called ghost");
    world_close(&world);
}

static void a_resumed_provider_keeps_the_limit_it_was_paused_with(void) {
    connector_world world;
    plugin_keys keys;
    weivel_c_operation_answer answer;
    world_open(&world);
    plugin_keys_describe(&keys, world.connector);
    limit_open(&world, "600");
    CHECK(called(&keys, "pause", "open", NULL, &answer) == WEIVEL_C_STATUS_OK);
    finished(&answer);
    CHECK(called(&keys, "resume", "open", NULL, &answer) == WEIVEL_C_STATUS_OK);
    finished(&answer);
    expect_state(&keys, "limited", NULL);
    world_close(&world);
}

/** The settings no longer hold the provider once `remove` calls it, and one added under its name later starts anew. */
static void a_removed_provider_leaves_its_key_and_no_pause(void) {
    connector_world world;
    plugin_keys keys;
    weivel_c_operation_answer answer;
    world_open(&world);
    plugin_keys_describe(&keys, world.connector);
    set_a_key(&keys, "open");
    CHECK(called(&keys, "pause", "open", NULL, &answer) == WEIVEL_C_STATUS_OK);
    finished(&answer);
    world_set(&world, "{\"providers\": []}");
    expect_answered(called(&keys, "forget", "open", NULL, &answer), &answer, "{\"provider\": \"open\"}");
    CHECK(world_secret_named(&world, "provider.open.key.1") != NULL);
    expect_state(&keys, "unused", NULL);
    world_set(&world, "{\"providers\": [" OPEN_ALONE "]}");
    expect_state(&keys, "ready", "key saved");
    world_close(&world);
}

int main(void) {
    spisor_json_use_library_allocator();
    a_key_is_set_used_and_removed();
    a_key_is_for_the_origin_it_was_set_for();
    a_key_without_an_provider_stays_until_it_is_removed();
    a_key_is_not_listed_for_an_id_an_provider_spells_in_another_case();
    a_noted_key_that_is_not_there_is_not_listed();
    a_fresh_key_starts_without_the_old_one_s_cooldown();
    a_set_key_killed_once_the_key_is_stored_leaves_no_old_cooldown();
    a_fresh_key_set_while_a_request_reads_the_old_one_s_cooldown_starts_without_it();
    a_fresh_key_does_not_cool_for_a_limit_of_the_old_one();
    the_secrets_are_never_used_under_the_lock();
    a_key_replaced_right_after_a_request_read_the_old_one_does_not_cool_for_it(0);
    a_key_replaced_right_after_a_request_read_the_old_one_does_not_cool_for_it(1);
    expect_a_wait_ended_by(ask_until_cancelled, cancel_the_request, "a cancel");
    expect_a_wait_ended_by(ask_until_cancelled, deactivate, "a deactivation");
    expect_a_wait_ended_by(set_until_stopped, deactivate, "a deactivation during set-key");
    refuses_a_key_it_cannot_use_without_naming_it();
    lists_each_provider_its_key_and_why_one_is_skipped();
    warns_of_an_provider_the_network_can_read_where_it_is_given_a_key_and_listed();
    lists_the_numbers_a_default_stands_in_for();
    a_limited_provider_is_listed_with_when_it_frees();
    a_refused_key_is_listed_as_refused_until_a_request_goes_through();
    a_provider_whose_keys_cannot_be_read_is_listed_with_the_reason();
    a_kept_key_that_cannot_be_read_hides_no_provider();
    a_paused_provider_sends_nothing_until_it_is_resumed();
    a_resumed_provider_keeps_the_limit_it_was_paused_with();
    a_removed_provider_leaves_its_key_and_no_pause();
    return check_summary("keys_test");
}
