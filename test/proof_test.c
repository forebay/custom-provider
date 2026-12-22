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
#define MOST_ARGUMENTS 12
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
    {"/held/chat/completions", 200, EVENT_STREAM,
     "data: {\"id\":\"r5\",\"model\":\"small-1\",\"choices\":[{\"index\":0,\"delta\":{\"role\":\"assistant\","
     "\"content\":\"Only this\"}}]}\n\n",
     1},
};

/** Every endpoint the proof asks, at the vendor server's port, and a further access setting naming its origin. */
static void write_endpoints(host_world *world, unsigned short port) {
    static const char *const ENDPOINTS[][4] = {
        {"open", "v1", "openai", "small"},     {"whole", "whole", "openai", "small"},
        {"gem", "v1beta", "gemini", "flash"},  {"ant", "v1", "anthropic", "opus"},
        {"limited", "limited", "openai", "m"}, {"held", "held", "openai", "m"},
    };
    char settings[SETTINGS_BYTES];
    size_t used = (size_t)snprintf(settings, sizeof settings, "{\"proof_origin\": \"http://127.0.0.1:%u\", "
                                                              "\"endpoints\": [", (unsigned)port);
    for (size_t index = 0; index < sizeof ENDPOINTS / sizeof ENDPOINTS[0]; index++) {
        const char *const *entry = ENDPOINTS[index];
        used += (size_t)snprintf(settings + used, sizeof settings - used,
                                 "%s{\"id\": \"%s\", \"baseUrl\": \"http://127.0.0.1:%u/%s\", \"format\": \"%s\", "
                                 "\"models\": [\"%s\"]}",
                                 index == 0 ? "" : ", ", entry[0], (unsigned)port, entry[1], entry[2], entry[3]);
    }
    snprintf(settings + used, sizeof settings - used, "]}");
    write_access_store(world, PROVIDER, settings);
}

/** plugin.json with a further access entry, a text setting of the user's naming the vendor server's origin. */
static char *manifest_reaching_the_vendor(void) {
    cJSON *manifest = json_in(PROVIDER_SOURCE_PATH, "plugin.json");
    cJSON *entry = cJSON_CreateObject();
    cJSON_AddStringToObject(entry, "kind", "network");
    cJSON_AddStringToObject(entry, "mode", "connect");
    cJSON_AddStringToObject(entry, "target", "setting:proof_origin");
    cJSON_AddItemToArray(cJSON_GetObjectItemCaseSensitive(manifest, "access"), entry);
    cJSON *setting = cJSON_AddObjectToObject(cJSON_GetObjectItemCaseSensitive(manifest, "settings"), "proof_origin");
    cJSON_AddStringToObject(setting, "type", "text");
    char *text = cJSON_Print(manifest);
    cJSON_Delete(manifest);
    return text;
}

/** The built provider under plugin.json, or under it with the access entry the proof's vendor needs. */
static void list_provider(host_world *world, int reaching_the_vendor) {
    if (!reaching_the_vendor) {
        list_built_plugin(world, PROVIDER_SOURCE_PATH "/plugin.json", PROVIDER_PLUGIN_PATH);
        return;
    }
    char *manifest = manifest_reaching_the_vendor();
    char *folder = runtime_joined(world->base.root, "inputs/" PROVIDER);
    write_in(folder, "plugin.json", manifest);
    char *path = runtime_joined(folder, "plugin.json");
    list_built_plugin(world, path, PROVIDER_PLUGIN_PATH);
    spisor_memory_release(path);
    spisor_memory_release(folder);
    cJSON_free(manifest);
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
             "\"cancel\": {\"call\": {\"service\": \"" CALLER ":calls\", \"method\": \"cancel\"}}}}",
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

static void install_world(host_world *world, const char *label, int reaching_the_vendor, unsigned short port) {
    start_world_at(world, "provider-proof", label);
    install_fake_application(world);
    install_base *base = &world->base;
    list_native_spisor_host(base, "1.0.0");
    char *runtime_folder = runtime_joined(PLAIN_HTTP_BUNDLES_PATH, "runtime");
    list_runtime_staged_in(base, runtime_folder);
    spisor_memory_release(runtime_folder);
    cJSON *application = application_json(APPLICATION_ID, APPLICATION_ID, "{\"fake\": \"fixture-pkg\"}");
    list_loader_requiring(base, LOADER_ID, "1.0.0", application, "[]", 0, "[]", "[\"" PROVIDER "\", \"" CALLER "\"]");
    list_provider(world, reaching_the_vendor);
    write_endpoints(world, port);
    list_caller(world);
    list_forebay_library(base);
    list_staged_c_host(base);
    write_catalog(base);
    CHECK(world_install(world, NULL, world->bin) == 0);
}

/** Runs `plugin`'s `action` with the NULL-ended `inputs`, expecting its exit code to be zero or not and `expected`. */
static void expect_run(host_world *world, const char *plugin, const char *action, const char *const *inputs,
                       int succeeds, const char *expected) {
    const char *arguments[MOST_ARGUMENTS] = {"action", LOADER_ID, plugin, action};
    size_t count = 4;
    for (size_t index = 0; inputs != NULL && inputs[index] != NULL; index++) {
        arguments[count++] = "--input";
        arguments[count++] = inputs[index];
    }
    program run;
    int code = world_run(world, &run, arguments, NULL);
    const char *printed = succeeds ? run.out : run.err;
    if ((code == 0) != succeeds || printed == NULL || strstr(printed, expected) == NULL) {
        fprintf(stderr, "%s %s: expected \"%s\", got %d: %s\n%s\n", plugin, action, expected, code, run.out, run.err);
        check_failures++;
    }
    CHECK(run.out == NULL || strstr(run.out, KEY) == NULL);
    CHECK(run.err == NULL || strstr(run.err, KEY) == NULL);
    program_free(&run);
}

static void expect_reply(host_world *world, const char *model, int stream, const char *expected) {
    char model_input[64];
    snprintf(model_input, sizeof model_input, "model=%s", model);
    const char *const inputs[] = {model_input, stream ? "stream=yes" : NULL, NULL};
    expect_run(world, CALLER, "handle", inputs, 1, expected);
}

static void set_key(host_world *world, const char *endpoint) {
    char endpoint_input[64];
    snprintf(endpoint_input, sizeof endpoint_input, "endpoint=%s", endpoint);
    const char *const inputs[] = {endpoint_input, "key=" KEY, NULL};
    expect_run(world, PROVIDER, "set-key", inputs, 1, "\"hasKey\":true");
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

static void a_key_is_asked_for_set_and_used(host_world *world, vendor_server *vendor) {
    static const char *const GHOST[] = {"endpoint=ghost", "key=" KEY, NULL};
    expect_run(world, CALLER, "models", NULL, 1,
               PROVIDER ": open/small whole/small gem/flash ant/opus limited/m held/m");
    expect_run(world, PROVIDER, "endpoints", NULL, 1, "{\"id\":\"open\",\"hasKey\":false");
    expect_reply(world, "open/small", 0, "failure 401");
    expect_run(world, PROVIDER, "set-key", GHOST, 0, "no endpoint called ghost");
    expect_asked(vendor, "POST ", 0);
    set_key(world, "open");
    expect_run(world, PROVIDER, "endpoints", NULL, 1, "{\"id\":\"open\",\"hasKey\":true");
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
             "{\"proof_origin\": \"http://127.0.0.1:%u\", \"endpoints\": [{\"id\": \"open\", \"baseUrl\": "
             "\"http://localhost:%u/v1\", \"format\": \"openai\", \"models\": [\"small\"]}]}",
             (unsigned)vendor_server_port(vendor), (unsigned)vendor_server_port(vendor));
    write_access_store(world, PROVIDER, settings);
    expect_reply(world, "open/small", 1, "failure 401");
    expect_run(world, PROVIDER, "endpoints", NULL, 1,
               "\"keysWithoutEndpoint\":[\"whole\",\"gem\",\"ant\",\"limited\",\"held\"]");
    expect_run(world, PROVIDER, "remove-key", GEM, 1, "\"hasKey\":false");
    write_endpoints(world, vendor_server_port(vendor));
    expect_run(world, PROVIDER, "endpoints", NULL, 1, "{\"id\":\"ant\",\"hasKey\":true");
    expect_run(world, PROVIDER, "endpoints", NULL, 1, "{\"id\":\"gem\",\"hasKey\":false");
    expect_reply(world, "open/small", 1, "stream: Hi from openai, ended");
}

/** The host's own `http` tells of the address, which is never asked anything here. */
static void an_endpoint_the_network_can_read_is_warned_of(host_world *world) {
    static const char *const NAS[] = {"endpoint=nas", "key=" KEY, NULL};
    write_access_store(world, PROVIDER,
                       "{\"endpoints\": [{\"id\": \"nas\", \"baseUrl\": \"http://192.168.0.2:8080/v1\", "
                       "\"format\": \"openai\", \"models\": [\"small\"]}]}");
    expect_run(world, PROVIDER, "set-key", NAS, 1, "\"hasKey\":true,\"warning\":\"other devices in your network");
    expect_run(world, PROVIDER, "endpoints", NULL, 1,
               "\"models\":[\"small\"],\"warning\":\"other devices in your network");
}

static void the_provider_serves_every_format_through_the_host(vendor_server *vendor) {
    host_world world;
    install_world(&world, "serves", 1, vendor_server_port(vendor));
    a_key_is_asked_for_set_and_used(&world, vendor);
    each_format_is_served(&world, vendor);
    a_429_cools_the_endpoint_across_runs(&world, vendor);
    a_cancel_ends_an_answer_the_vendor_holds_open(&world);
    a_key_outlives_its_endpoint(&world, vendor);
    an_endpoint_the_network_can_read_is_warned_of(&world);
    finish_world(&world);
}

/** Under plugin.json as it ships, whose access the host does not read an endpoint's origin from. */
static void an_origin_its_access_does_not_name_is_thrown_and_never_asked(void) {
    vendor_server *vendor = vendor_server_start(ROUTES, sizeof ROUTES / sizeof ROUTES[0]);
    host_world world;
    char refusal[128];
    install_world(&world, "refused", 0, vendor_server_port(vendor));
    set_key(&world, "open");
    snprintf(refusal, sizeof refusal, "thrown: custom-provider could not serve the request: custom-provider may not "
                                      "reach http://127.0.0.1:%u", (unsigned)vendor_server_port(vendor));
    expect_reply(&world, "open/small", 0, refusal);
    expect_asked(vendor, "POST ", 0);
    finish_world(&world);
    vendor_server_stop(vendor);
}

int main(void) {
    user_path_guard guard;
    guard_user_path(&guard);
    vendor_server *vendor = vendor_server_start(ROUTES, sizeof ROUTES / sizeof ROUTES[0]);
    CHECK(vendor != NULL);
    if (vendor != NULL) {
        the_provider_serves_every_format_through_the_host(vendor);
        vendor_server_stop(vendor);
        an_origin_its_access_does_not_name_is_thrown_and_never_asked();
    }
    expect_user_path_unchanged(&guard);
    return check_summary("proof_test");
}
