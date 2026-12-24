/**
 * @file
 * The provider through the real host: spisor-host installs a loader requiring this repo's built plugin and the
 * test-only caller plugin, both in the c-host layer, beside the built forebay-library, whose services the provider
 * consumes and whose `forebay.provider` contract the host checks it against, and the runtime that takes plain http. A
 * vendor server on loopback answers for every endpoint. Each action is one run of the host, so what one run leaves,
 * a key or a cooldown, the next finds in the host's own places.
 */

#include "c_plugin_fixture.h"

#include "vendor_server.h"

#define PROVIDER "custom-provider"
#define CALLER "provider-caller"
#define KEY "proof-key-123456"
#define SECOND_KEY "proof-key-654321"
#define MOST_ARGUMENTS 16
#define LOG_BYTES 65536
#define SETTINGS_BYTES 2048
#define EVENT_STREAM "Content-Type: text/event-stream\r\n"
#define JSON_BODY "Content-Type: application/json\r\n"

static const vendor_route ROUTES[] = {
    {"/v1/chat/completions", 200, EVENT_STREAM,
     "data: {\"id\":\"r1\",\"model\":\"small-1\",\"choices\":[{\"index\":0,\"delta\":{\"role\":\"assistant\","
     "\"content\":\"Hi from openai\"}}]}\n\n"
     "data: {\"id\":\"r1\",\"choices\":[{\"index\":0,\"delta\":{},\"finish_reason\":\"stop\"}]}\n\ndata: [DONE]\n\n",
     0},
    {"/whole/chat/completions", 200, JSON_BODY,
     "{\"id\":\"r2\",\"model\":\"small-1\",\"choices\":[{\"index\":0,\"message\":{\"role\":\"assistant\","
     "\"content\":\"Whole from openai\"},\"finish_reason\":\"stop\"}]}",
     0},
    {"/v1beta/models/flash:streamGenerateContent?alt=sse", 200, EVENT_STREAM,
     "data: {\"responseId\":\"r3\",\"modelVersion\":\"flash-1\",\"candidates\":[{\"content\":{\"role\":\"model\","
     "\"parts\":[{\"text\":\"Hi from gemini\"}]},\"finishReason\":\"STOP\"}]}\n\n",
     0},
    {"/v1/messages", 200, JSON_BODY,
     "{\"id\":\"r4\",\"type\":\"message\",\"role\":\"assistant\",\"model\":\"opus-1\",\"content\":[{\"type\":\"text\","
     "\"text\":\"Hi from anthropic\"}],\"stop_reason\":\"end_turn\",\"usage\":{\"input_tokens\":1,"
     "\"output_tokens\":2}}",
     0},
    {"/limited/chat/completions", 429, JSON_BODY "Retry-After: 600\r\n", "{\"error\":\"slow down\"}", 0},
    {"/v1/models", 200, JSON_BODY, "{\"object\":\"list\",\"data\":[{\"id\":\"small\"},{\"id\":\"large\"}]}", 0},
    {"/held/chat/completions", 200, EVENT_STREAM,
     "data: {\"id\":\"r5\",\"model\":\"small-1\",\"choices\":[{\"index\":0,\"delta\":{\"role\":\"assistant\","
     "\"content\":\"Only this\"}}]}\n\n",
     1},
};

/** Every endpoint the proof asks, at the vendor server's port. */
static void write_endpoints(host_world *world, unsigned short port) {
    static const char *const ENDPOINTS[][4] = {
        {"open", "v1", "openai", "\"small\""},
        {"whole", "whole", "openai", "{\"id\": \"small\", \"context\": 32768, \"output\": 4096}"},
        {"gem", "v1beta", "gemini", "\"flash\""},  {"ant", "v1", "anthropic", "\"opus\""},
        {"limited", "limited", "openai", "\"m\""}, {"held", "held", "openai", "\"m\""},
    };
    char settings[SETTINGS_BYTES];
    size_t used = (size_t)snprintf(settings, sizeof settings, "{\"endpoints\": [");
    for (size_t index = 0; index < sizeof ENDPOINTS / sizeof ENDPOINTS[0]; index++) {
        const char *const *entry = ENDPOINTS[index];
        used += (size_t)snprintf(settings + used, sizeof settings - used,
                                 "%s{\"id\": \"%s\", \"baseUrl\": \"http://127.0.0.1:%u/%s\", \"format\": \"%s\", "
                                 "\"models\": [%s]}",
                                 index == 0 ? "" : ", ", entry[0], (unsigned)port, entry[1], entry[2], entry[3]);
    }
    snprintf(settings + used, sizeof settings - used, "]}");
    write_access_store(world, PROVIDER, settings);
}

static void list_caller(host_world *world) {
    char manifest[2048];
    snprintf(manifest, sizeof manifest,
             "{\"id\": \"" CALLER "\", \"importName\": \"" CALLER "\", \"api\": 1, \"version\": \"1.0.0\", "
             "\"language\": \"c\", \"entry\": \"%s\", "
             "\"capabilities\": {\"provides\": [], \"consumes\": [\"forebay.provider\"]}, "
             "\"services\": {\"provides\": [\"" CALLER ":calls\"], \"consumes\": []}, "
             "\"actions\": {"
             "\"models\": {\"call\": {\"service\": \"" CALLER ":calls\", \"method\": \"models\"}}, "
             "\"handle\": {\"call\": {\"service\": \"" CALLER ":calls\", \"method\": \"handle\"}}, "
             "\"cancel\": {\"call\": {\"service\": \"" CALLER ":calls\", \"method\": \"cancel\"}}, "
             "\"accounts\": {\"call\": {\"service\": \"" CALLER ":calls\", \"method\": \"accounts\"}}}}",
             file_name_of(CALLER_PLUGIN_PATH));
    char *folder = runtime_joined(world->base.root, "inputs/" CALLER);
    write_in(folder, "plugin.json", manifest);
    char *path = runtime_joined(folder, "plugin.json");
    list_built_plugin(world, path, CALLER_PLUGIN_PATH);
    spisor_memory_release(path);
    spisor_memory_release(folder);
}

/** forebay-library as built: its declaration beside its binary, at the version the declaration says. */
static void list_forebay_library(install_base *base) {
    cJSON *declaration = json_in(FOREBAY_LIBRARY_SOURCE_PATH, "library.json");
    const char *version = text_at(declaration, "version");
    cJSON *item = catalog_item(base, "forebay-library", "library", NULL, version);
    list_platform_copy(base, item, "forebay-library", version, "library.json",
                       FOREBAY_LIBRARY_SOURCE_PATH "/library.json");
    list_platform_copy(base, item, "forebay-library", version, file_name_of(FOREBAY_LIBRARY_PATH),
                       FOREBAY_LIBRARY_PATH);
    cJSON_Delete(declaration);
}

static void install_world(host_world *world, const char *label, unsigned short port) {
    start_world_at(world, "provider-proof", label);
    install_fake_application(world);
    install_base *base = &world->base;
    list_native_spisor_host(base, "1.0.0");
    char *runtime_folder = runtime_joined(PLAIN_HTTP_BUNDLES_PATH, "runtime");
    list_runtime_staged_in(base, runtime_folder);
    spisor_memory_release(runtime_folder);
    cJSON *application = application_json(APPLICATION_ID, APPLICATION_ID, "{\"fake\": \"fixture-pkg\"}");
    list_loader_requiring(base, LOADER_ID, "1.0.0", application, "[]", 0, "[]", "[\"" PROVIDER "\", \"" CALLER "\"]");
    list_built_plugin(world, PROVIDER_SOURCE_PATH "/plugin.json", PROVIDER_PLUGIN_PATH);
    write_endpoints(world, port);
    list_caller(world);
    list_forebay_library(base);
    list_staged_c_host(base);
    write_catalog(base);
    CHECK(world_install(world, NULL, world->bin) == 0);
}

/** The path, freed by the caller, of a file whose one line is `key`, for a run to read as its standard input. */
static char *write_key(host_world *world, const char *key) {
    char line[64];
    snprintf(line, sizeof line, "%s\n", key);
    write_in(world->base.root, "typed", line);
    return runtime_joined(world->base.root, "typed");
}

/**
 * Runs `plugin`'s `action` with the NULL-ended `inputs`, handed `key` unless it is NULL, expecting its exit code to be zero
 * or not and `expected`.
 */
static void expect_run_handed(host_world *world, const char *plugin, const char *action, const char *const *inputs,
                              const char *key, int succeeds, const char *expected) {
    const char *arguments[MOST_ARGUMENTS] = {"action", LOADER_ID, plugin, action};
    size_t count = 4;
    for (size_t index = 0; inputs != NULL && inputs[index] != NULL; index++) {
        if (strncmp(inputs[index], "--", 2) != 0) {
            arguments[count++] = "--input";
        }
        arguments[count++] = inputs[index];
    }
    program run;
    char *typed = key != NULL ? write_key(world, key) : NULL;
    int code = key != NULL ? world_run_reading(world, &run, arguments, typed) : world_run(world, &run, arguments, NULL);
    spisor_memory_release(typed);
    const char *printed = succeeds ? run.out : run.err;
    if ((code == 0) != succeeds || printed == NULL || strstr(printed, expected) == NULL) {
        fprintf(stderr, "%s %s: expected \"%s\", got %d: %s\n%s\n", plugin, action, expected, code, run.out, run.err);
        check_failures++;
    }
    CHECK(run.out == NULL || strstr(run.out, KEY) == NULL);
    CHECK(run.err == NULL || strstr(run.err, KEY) == NULL);
    CHECK(run.out == NULL || strstr(run.out, SECOND_KEY) == NULL);
    CHECK(run.err == NULL || strstr(run.err, SECOND_KEY) == NULL);
    program_free(&run);
}

static void expect_run_given(host_world *world, const char *plugin, const char *action, const char *const *inputs,
                             int gives_key, int succeeds, const char *expected) {
    expect_run_handed(world, plugin, action, inputs, gives_key ? KEY : NULL, succeeds, expected);
}

static void expect_run(host_world *world, const char *plugin, const char *action, const char *const *inputs,
                       int succeeds, const char *expected) {
    expect_run_given(world, plugin, action, inputs, 0, succeeds, expected);
}

/** Gives the endpoint the key as a script does, on the action's standard input. */
static void expect_set_key(host_world *world, const char *endpoint, int succeeds, const char *expected) {
    char endpoint_input[64];
    snprintf(endpoint_input, sizeof endpoint_input, "endpoint=%s", endpoint);
    const char *const inputs[] = {endpoint_input, NULL};
    expect_run_given(world, PROVIDER, "set-key", inputs, 1, succeeds, expected);
}

static void expect_reply(host_world *world, const char *model, int stream, const char *expected) {
    char model_input[64];
    snprintf(model_input, sizeof model_input, "model=%s", model);
    const char *const inputs[] = {model_input, stream ? "stream=yes" : NULL, NULL};
    expect_run(world, CALLER, "handle", inputs, 1, expected);
}

static void set_key(host_world *world, const char *endpoint) {
    expect_set_key(world, endpoint, 1, "\"hasKey\":true");
}

static size_t occurrences(const char *text, const char *part) {
    size_t count = 0;
    for (const char *at = strstr(text, part); at != NULL; at = strstr(at + 1, part)) {
        count++;
    }
    return count;
}

static void expect_asked(vendor_server *vendor, const char *part, size_t times) {
    char *log = malloc(LOG_BYTES);
    vendor_server_read_log(vendor, log, LOG_BYTES);
    if (occurrences(log, part) != times) {
        fprintf(stderr, "the vendor was asked \"%s\" %u times, not %u:\n%s\n", part, (unsigned)occurrences(log, part),
                (unsigned)times, log);
        check_failures++;
    }
    free(log);
}

#define LISTED(id) "{\"id\":\"" id "\",\"label\":\"" id "\",\"state\":"
#define LISTED_WITH_KEY(id) LISTED(id) "\"ready\",\"said\":\"key saved\""
#define LISTED_WITHOUT_KEY(id) LISTED(id) "\"problem\",\"said\":\"no key saved"

static void a_key_is_asked_for_set_and_used(host_world *world, vendor_server *vendor) {
    static const char *const ON_THE_COMMAND_LINE[] = {"endpoint=open", "key=" KEY, NULL};
    expect_run(world, CALLER, "models", NULL, 1,
               PROVIDER ": open/small whole/small[32768] gem/flash ant/opus limited/m held/m");
    expect_run(world, PROVIDER, "endpoints", NULL, 1, LISTED_WITHOUT_KEY("open"));
    expect_reply(world, "open/small", 0, "failure 401");
    expect_set_key(world, "ghost", 0, "no endpoint called ghost");
    expect_run(world, PROVIDER, "set-key", ON_THE_COMMAND_LINE, 0,
               "the input key of " PROVIDER "'s set-key is a secret");
    expect_run(world, PROVIDER, "endpoints", NULL, 1, LISTED_WITHOUT_KEY("open"));
    expect_asked(vendor, "POST ", 0);
    set_key(world, "open");
    expect_run(world, PROVIDER, "endpoints", NULL, 1, LISTED_WITH_KEY("open"));
    expect_reply(world, "open/small", 1, "stream: Hi from openai, ended");
    expect_asked(vendor, "POST /v1/chat/completions ", 1);
    expect_asked(vendor, "Authorization: Bearer " KEY, 1);
}

static void each_format_is_served(host_world *world, vendor_server *vendor) {
    set_key(world, "whole");
    set_key(world, "gem");
    set_key(world, "ant");
    expect_reply(world, "whole/small", 0, "response: Whole from openai");
    expect_reply(world, "whole/small", 1, "stream: Whole from openai, ended");
    expect_reply(world, "gem/flash", 1, "stream: Hi from gemini, ended");
    expect_reply(world, "ant/opus", 0, "response: Hi from anthropic");
    expect_asked(vendor, "x-goog-api-key: " KEY, 1);
    expect_asked(vendor, "x-api-key: " KEY, 1);
    expect_asked(vendor, "anthropic-version: 2023-06-01", 1);
}

static void a_429_cools_the_endpoint_across_runs(host_world *world, vendor_server *vendor) {
    set_key(world, "limited");
    expect_reply(world, "limited/m", 0, "failure 429 retry after 600000: {\\\"error\\\":\\\"slow down\\\"}");
    expect_reply(world, "limited/m", 0, "endpoint limited is cooling down");
    expect_asked(vendor, "POST /limited/chat/completions ", 1);
}

/** What a proxy does with a limited account: it asks for the others and goes on with the next free one, whose key is sent. */
static void a_second_account_is_added_and_asked_next(host_world *world, vendor_server *vendor) {
    static const char *const ADDED[] = {"endpoint=limited", "name=work", NULL};
    static const char *const LIMITED[] = {"model=limited/m", NULL};
    static const char *const ON_THE_SECOND[] = {"model=limited/m", "account=2", NULL};
    static const char *const FIRST[] = {"endpoint=limited", "account=work", NULL};
    expect_run_handed(world, PROVIDER, "add-account", ADDED, KEY, 0, "this is the key account 1 already has");
    expect_run_handed(world, PROVIDER, "add-account", ADDED, SECOND_KEY, 1, "\"account\":\"2\"");
    expect_run(world, CALLER, "accounts", LIMITED, 1, "accounts, status 0: 1 limited 2 free");
    expect_run(world, PROVIDER, "endpoints", NULL, 1, "Account 2 (work) answers next.");
    expect_run(world, CALLER, "handle", ON_THE_SECOND, 1, "failure 429 retry after 600000");
    expect_asked(vendor, "Authorization: Bearer " SECOND_KEY, 1);
    expect_run(world, CALLER, "accounts", LIMITED, 1, "accounts, status 0: 1 limited 2 limited");
    expect_run(world, PROVIDER, "first-account", FIRST, 1, "\"endpoint\":\"limited\"");
    expect_run(world, CALLER, "accounts", LIMITED, 1, "accounts, status 0: 2 limited 1 limited");
    expect_asked(vendor, "POST /limited/chat/completions ", 2);
    expect_run(world, PROVIDER, "remove-account", FIRST, 1, "\"hasKey\":true");
    expect_run(world, CALLER, "accounts", LIMITED, 1, "accounts, status 0: 1 limited");
}

/** The vendor never ends this answer, so only a cancel ends the request reading it whole, or the stream it is. */
static void a_cancel_ends_an_answer_the_vendor_holds_open(host_world *world) {
    static const char *const HELD[] = {"model=held/m", NULL};
    static const char *const STREAMED[] = {"model=held/m", "stream=yes", NULL};
    set_key(world, "held");
    expect_run(world, CALLER, "cancel", HELD, 1, "thrown: custom-provider: the request was cancelled");
    expect_run(world, CALLER, "cancel", STREAMED, 1,
               "stream: Only this, failed: custom-provider: the request was cancelled");
}

/** Each application has its own endpoints and all share the keys, so one is kept until it is removed by its name. */
static void a_key_outlives_its_endpoint(host_world *world, vendor_server *vendor) {
    static const char *const GEM[] = {"endpoint=gem", NULL};
    char settings[SETTINGS_BYTES];
    snprintf(settings, sizeof settings,
             "{\"endpoints\": [{\"id\": \"open\", \"baseUrl\": \"http://localhost:%u/v1\", "
             "\"format\": \"openai\", \"models\": [\"small\"]}]}",
             (unsigned)vendor_server_port(vendor));
    write_access_store(world, PROVIDER, settings);
    expect_reply(world, "open/small", 1, "failure 401");
    static const char *const UNUSED[] = {"whole", "gem", "ant", "limited", "held"};
    for (size_t index = 0; index < sizeof UNUSED / sizeof UNUSED[0]; index++) {
        char listed[128];
        snprintf(listed, sizeof listed, LISTED("%s") "\"unused\"", UNUSED[index], UNUSED[index]);
        expect_run(world, PROVIDER, "endpoints", NULL, 1, listed);
    }
    expect_run(world, PROVIDER, "remove-key", GEM, 1, "\"hasKey\":false");
    write_endpoints(world, vendor_server_port(vendor));
    expect_run(world, PROVIDER, "endpoints", NULL, 1, LISTED_WITH_KEY("ant"));
    expect_run(world, PROVIDER, "endpoints", NULL, 1, LISTED_WITHOUT_KEY("gem"));
    expect_reply(world, "open/small", 1, "stream: Hi from openai, ended");
}

/** The host's own `http` tells of the address, which is never asked anything here. */
static void an_endpoint_the_network_can_read_is_warned_of(host_world *world) {
    write_access_store(world, PROVIDER,
                       "{\"endpoints\": [{\"id\": \"nas\", \"baseUrl\": \"http://192.168.0.2:8080/v1\", "
                       "\"format\": \"openai\", \"models\": [\"small\"]}]}");
    expect_set_key(world, "nas", 1, "\"hasKey\":true,\"warning\":\"plain http to an address in your network");
    expect_run(world, PROVIDER, "endpoints", NULL, 1,
               "\"models\":[\"small\"],\"warning\":\"plain http to an address in your network");
}

/**
 * One action writes the setting the plugin itself may not, checks the key and undoes the endpoint when it is refused or
 * the user is asked first which of its models to use.
 */
static void an_endpoint_is_added_paused_and_removed_by_its_actions(host_world *world, vendor_server *vendor) {
    char address[64];
    char allowed[64];
    snprintf(address, sizeof address, "baseUrl=http://localhost:%u/v1", (unsigned)vendor_server_port(vendor));
    snprintf(allowed, sizeof allowed, "--allow=%s", address + strlen("baseUrl="));
    const char *const ADDED[] = {"endpoint=quark", address, "format=openai", "models=small, large", allowed, NULL};
    const char *const WRONG[] = {"endpoint=wrong", "baseUrl=ftp://a.example", "format=openai", "models=small",
                                 "--allow=ftp://a.example", NULL};
    const char *const UNASKED[] = {"endpoint=quark", address, "format=openai", "models=small", NULL};
    const char *const WITHOUT_MODELS[] = {"endpoint=quark", address, "format=openai", allowed, NULL};
    static const char *const NO_SERVICE[] = {"service=nobody", NULL};
    static const char *const QUARK[] = {"endpoint=quark", NULL};
    const char *const TAKEN_OUT[] = {"endpoint=quark", allowed, NULL};
    expect_run_given(world, PROVIDER, "add", UNASKED, 1, 0, "was not allowed");
    expect_run_given(world, PROVIDER, "add", NO_SERVICE, 1, 0, "there is no service called nobody");
    expect_run_given(world, PROVIDER, "add", WITHOUT_MODELS, 1, 1,
                     "\"choices\":[{\"value\":\"small\",\"label\":\"small\"},{\"value\":\"large\",\"label\":\"large\"}]");
    expect_run_given(world, PROVIDER, "add", ADDED, 1, 1, "\"hasKey\":true");
    expect_run(world, PROVIDER, "endpoints", NULL, 1, LISTED_WITH_KEY("quark"));
    expect_run_given(world, PROVIDER, "add", ADDED, 1, 0, "there is already one called quark");
    expect_run_given(world, PROVIDER, "add", WRONG, 1, 0, "the address is neither an https url");
    expect_run(world, PROVIDER, "endpoints", NULL, 1, "{\"id\":\"quark/small\",\"name\":\"quark / small\",\"item\":\"quark\"}");
    expect_reply(world, "quark/small", 1, "stream: Hi from openai, ended");
    expect_run(world, PROVIDER, "pause", QUARK, 1, "\"endpoint\":\"quark\"");
    expect_reply(world, "quark/small", 1, "is paused");
    expect_run(world, PROVIDER, "resume", QUARK, 1, "\"endpoint\":\"quark\"");
    expect_reply(world, "quark/small", 1, "stream: Hi from openai, ended");
    expect_run(world, PROVIDER, "remove", TAKEN_OUT, 1, "\"endpoint\":\"quark\"");
    expect_run(world, PROVIDER, "endpoints", NULL, 1, LISTED("quark") "\"unused\"");
    expect_run(world, PROVIDER, "remove-key", QUARK, 1, "\"hasKey\":false");
}

static void the_provider_serves_every_format_through_the_host(vendor_server *vendor) {
    host_world world;
    install_world(&world, "serves", vendor_server_port(vendor));
    a_key_is_asked_for_set_and_used(&world, vendor);
    each_format_is_served(&world, vendor);
    a_429_cools_the_endpoint_across_runs(&world, vendor);
    a_second_account_is_added_and_asked_next(&world, vendor);
    a_cancel_ends_an_answer_the_vendor_holds_open(&world);
    a_key_outlives_its_endpoint(&world, vendor);
    an_endpoint_the_network_can_read_is_warned_of(&world);
    write_endpoints(&world, vendor_server_port(vendor));
    an_endpoint_is_added_paused_and_removed_by_its_actions(&world, vendor);
    finish_world(&world);
}

int main(void) {
    user_path_guard guard;
    guard_user_path(&guard);
    vendor_server *vendor = vendor_server_start(ROUTES, sizeof ROUTES / sizeof ROUTES[0]);
    CHECK(vendor != NULL);
    if (vendor != NULL) {
        the_provider_serves_every_format_through_the_host(vendor);
        vendor_server_stop(vendor);
    }
    expect_user_path_unchanged(&guard);
    return check_summary("proof_test");
}
