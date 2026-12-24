/**
 * @file
 * The takeover of what the plugin kept under its earlier name, laid out as that version wrote it: afterwards the
 * connector's own code finds the provider, its accounts and its key, and what the earlier version reads is untouched.
 */

#include <string.h>

#include "check.h"
#include "connector_settings.h"
#include "fake_secret_backend.h"
#include "provider_accounts.h"
#include "provider_keys.h"
#include "scratch.h"
#include "secrets.h"
#include "spisor/allocation.h"
#include "spisor/json_allocation.h"
#include "spisor/json_file.h"
#include "spisor/json_value.h"
#include "takeover.h"
#include "text.h"

#define KEY "sk-taken-over-123456"
#define OTHER_KEY "sk-second-account-1"
#define ORIGIN "https://quark.example"
#define SETTINGS                                                                                                       \
    "{\"endpoints\": [{\"id\": \"quark\", \"baseUrl\": \"https://quark.example/v1\", \"format\": \"openai\", "         \
    "\"models\": [\"small\"]}], \"idle_seconds\": 90}"
#define ACCOUNTS "{\"version\": 1, \"accounts\": [{\"id\": \"1\"}, {\"id\": \"2\", \"name\": \"work\"}]}"
#define SWITCHES                                                                                                       \
    "{\"plugins\": {\"custom-provider\": {\"enabled\": true}, \"proxy-pool\": {\"enabled\": false}}, "                 \
    "\"remembered\": {\"custom-provider\": {\"idle_seconds\": true}}}"
#define CHOSEN                                                                                                         \
    "{\"routing\": {\"modelMap\": {\"large\": [{\"provider\": \"custom-provider\", \"model\": \"quark/small\"}, "      \
    "{\"ownLogin\": true}, {\"provider\": \"another\", \"model\": \"m\"}]}}}"

typedef struct kept_home {
    char portable[512];
    char home[512];
    char secrets_file[512];
    runtime_secret_places secrets;
} kept_home;

static void write_at(const char *folder, const char *rest, const char *text) {
    char path[1024];
    char parent[1024];
    snprintf(path, sizeof path, "%s/%s", folder, rest);
    snprintf(parent, sizeof parent, "%s", path);
    *strrchr(parent, '/') = '\0';
    CHECK(spisor_make_directories(parent) == SPISOR_OK);
    CHECK(spisor_replace_file(path, (const uint8_t *)text, strlen(text)) == SPISOR_OK);
}

static void expect_file(const char *folder, const char *rest, const char *expected) {
    char path[1024];
    size_t length = 0;
    spisor_read_outcome outcome;
    snprintf(path, sizeof path, "%s/%s", folder, rest);
    uint8_t *text = spisor_read_file_reporting(path, &length, &outcome);
    int is_as_expected = expected == NULL ? text == NULL : text != NULL && strcmp((const char *)text, expected) == 0;
    if (!is_as_expected) {
        check_fail(rest, "holds %s", text == NULL ? "(nothing)" : (const char *)text);
    }
    spisor_memory_release(text);
}

static void set_secret(const kept_home *kept, const char *plugin, const char *name, const char *value) {
    runtime_secret_location location;
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    CHECK(runtime_set_secret(&kept->secrets, plugin, name, value, &location, &refusal) == SPISOR_OK);
}

static void expect_secret(const kept_home *kept, const char *plugin, const char *name, const char *expected) {
    char *value = NULL;
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    spisor_status status = runtime_get_secret(&kept->secrets, plugin, name, &value, &refusal);
    CHECK(expected == NULL ? status == SPISOR_NONE : status == SPISOR_OK && strcmp(value, expected) == 0);
    spisor_memory_release(value);
}

/** An empty home, its keys in the fake credential store unless `in_file`. */
static void lay_out(kept_home *kept, uint32_t in_file) {
    char folder[400];
    memset(kept, 0, sizeof *kept);
    scratch_folder(folder, sizeof folder);
    snprintf(kept->portable, sizeof kept->portable, "%s/portable", folder);
    snprintf(kept->home, sizeof kept->home, "%s/home", folder);
    snprintf(kept->secrets_file, sizeof kept->secrets_file, "%s/state/secrets.json", folder);
    kept->secrets.size = (uint32_t)sizeof kept->secrets;
    kept->secrets.secrets_file = kept->secrets_file;
    kept->secrets.force_file_store = in_file;
}

static void lay_out_as_before(kept_home *kept, uint32_t in_file) {
    lay_out(kept, in_file);
    write_at(kept->portable, "plugins/custom-provider/config.json", SETTINGS);
    write_at(kept->portable, "plugins/custom-provider/accounts/endpoint.quark.json", ACCOUNTS);
    write_at(kept->portable, "plugins/custom-provider/accounts/keys.json", "{\"accounts\": [{\"id\": \"quark\"}]}");
    write_at(kept->portable, "plugins/custom-provider/accounts/guard.quark.lock", "");
    write_at(kept->portable, "settings.json", SWITCHES);
    write_at(kept->home, "config/settings.json", "{\"plugins\": {}}");
    write_at(kept->home, "config/claude-code-proxy.json", CHOSEN);
    set_secret(kept, "custom-provider", "endpoint.quark.key.1", ORIGIN " " KEY);
    set_secret(kept, "custom-provider", "endpoint.quark.key.2", ORIGIN " " OTHER_KEY);
    set_secret(kept, "another-plugin", "endpoint.quark.key.1", "not ours");
}

static int take_over(const kept_home *kept, char *told, size_t capacity) {
    const char *homes[] = {kept->home};
    FILE *out = tmpfile();
    CHECK(out != NULL);
    int is_taken = takeover_run(kept->portable, &kept->secrets, homes, 1, out);
    rewind(out);
    told[fread(told, 1, capacity - 1, out)] = '\0';
    fclose(out);
    return is_taken;
}

static spisor_status read_setting(void *data, const char *key, spisor_value_tree *tree) {
    const cJSON *value = cJSON_GetObjectItemCaseSensitive(data, key);
    return value == NULL ? SPISOR_OK : spisor_value_of_json(value, tree);
}

static weivel_status get_secret(void *context, const char *name, weivel_standard_secret *secret,
                                weivel_standard_service_refusal *refusal) {
    const kept_home *kept = context;
    char *value = NULL;
    spisor_refusal given = SPISOR_INIT(spisor_refusal);
    (void)refusal;
    spisor_status status = runtime_get_secret(&kept->secrets, "custom-connector", name, &value, &given);
    if (status != SPISOR_OK) {
        return status == SPISOR_NONE ? WEIVEL_STATUS_NONE : WEIVEL_STATUS_REFUSED;
    }
    secret->bytes = (const uint8_t *)value;
    secret->length = strlen(value);
    secret->storage = value;
    return WEIVEL_STATUS_OK;
}

static void release_secret(void *context, weivel_standard_secret *secret) {
    (void)context;
    spisor_memory_release(secret->storage);
    secret->storage = NULL;
}

static void release_nothing(void *context, weivel_standard_service_refusal *refusal) {
    (void)context;
    (void)refusal;
}

static void expect_key(const kept_home *kept, const provider *asked, const char *account, const char *expected) {
    weivel_standard_secrets secrets = {0};
    char *key = NULL;
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    secrets.size = (uint32_t)sizeof secrets;
    secrets.context = (void *)kept;
    secrets.get = get_secret;
    secrets.release_secret = release_secret;
    secrets.release_refusal = release_nothing;
    CHECK(provider_key_read(&secrets, asked, account, &key, &refusal) == SPISOR_OK && strcmp(key, expected) == 0);
    provider_key_release(key);
}

static spisor_status note_nothing(void *context, const char *url, const char **note, spisor_refusal *refusal) {
    (void)context;
    (void)url;
    (void)refusal;
    *note = NULL;
    return SPISOR_OK;
}

/** Reads the new settings, accounts and keys with the code a request goes through. */
static void the_connector_finds_everything(const kept_home *kept) {
    char path[1024];
    spisor_json_file_state state;
    connector_settings settings;
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    snprintf(path, sizeof path, "%s/plugins/custom-connector/config.json", kept->portable);
    cJSON *stored = spisor_read_json_file(path, &state);
    cJSON_AddNumberToObject(stored, "request_seconds", 3600);
    cJSON_AddNumberToObject(stored, "body_limit_bytes", 33554432);
    const setting_source source = {stored, read_setting, NULL};
    runtime_http http = SPISOR_INIT(runtime_http);
    http.clear_note = note_nothing;
    CHECK(connector_settings_read(&source, &http, &settings, &refusal) == SPISOR_OK);
    CHECK(settings.providers.count == 1 && strcmp(settings.providers.items[0].id, "quark") == 0);
    if (settings.providers.count == 1) {
        expect_key(kept, &settings.providers.items[0], "1", KEY);
        expect_key(kept, &settings.providers.items[0], "2", OTHER_KEY);
    }
    connector_settings_release(&settings);
    cJSON_Delete(stored);
}

static void what_the_earlier_version_reads_is_untouched(const kept_home *kept) {
    expect_file(kept->portable, "plugins/custom-provider/config.json", SETTINGS);
    expect_file(kept->portable, "plugins/custom-provider/accounts/endpoint.quark.json", ACCOUNTS);
    expect_secret(kept, "custom-provider", "endpoint.quark.key.1", ORIGIN " " KEY);
    expect_secret(kept, "another-plugin", "endpoint.quark.key.1", "not ours");
}

static void expect_member(const char *folder, const char *rest, const char *part, const char *label) {
    char path[1024];
    spisor_json_file_state state;
    snprintf(path, sizeof path, "%s/%s", folder, rest);
    cJSON *tree = spisor_read_json_file(path, &state);
    char *text = cJSON_PrintUnformatted(tree);
    if (text == NULL || strstr(text, part) == NULL) {
        check_fail(label, "expected %s in %s", part, text == NULL ? "(nothing)" : text);
    }
    cJSON_free(text);
    cJSON_Delete(tree);
}

static void takes_over_everything_and_a_second_time_nothing(uint32_t in_file) {
    kept_home kept;
    char told[4096];
    fake_store_reset();
    lay_out_as_before(&kept, in_file);
    CHECK((fake_store_entry_count() == 0) == (in_file != 0));
    CHECK(take_over(&kept, told, sizeof told));
    CHECK(strstr(told, "FAILED") == NULL && strstr(told, "sk-") == NULL);
    the_connector_finds_everything(&kept);
    what_the_earlier_version_reads_is_untouched(&kept);
    expect_file(kept.portable, "plugins/custom-connector/accounts/provider.quark.json", ACCOUNTS);
    expect_file(kept.portable, "plugins/custom-connector/accounts/guard.quark.lock", NULL);
    expect_member(kept.portable, "settings.json", "\"custom-connector\":{\"enabled\":true}", "the switch");
    expect_member(kept.portable, "settings.json", "\"custom-connector\":{\"idle_seconds\":true}", "what is remembered");
    expect_member(kept.portable, "settings.json", "\"proxy-pool\":{\"enabled\":false}", "another plugin's switch");
    expect_member(kept.home, "config/claude-code-proxy.json",
                  "[{\"provider\":\"custom-connector\",\"model\":\"quark/small\"},{\"ownLogin\":true},{\"provider\":\"another\"",
                  "the chosen models");
    expect_file(kept.home, "config/claude-code-proxy.json.before-custom-connector", CHOSEN);
    CHECK(take_over(&kept, told, sizeof told));
    if (told[0] != '\0') {
        check_fail("a second run", "did %s", told);
    }
}

static void keeps_what_already_stands_under_the_new_name(void) {
    kept_home kept;
    char told[4096];
    lay_out_as_before(&kept, 1);
    write_at(kept.portable, "plugins/custom-connector/config.json", "{\"providers\": []}");
    set_secret(&kept, "custom-connector", "provider.quark.key.1", ORIGIN " newer");
    CHECK(take_over(&kept, told, sizeof told));
    expect_file(kept.portable, "plugins/custom-connector/config.json", "{\"providers\": []}");
    expect_secret(&kept, "custom-connector", "provider.quark.key.1", ORIGIN " newer");
    expect_secret(&kept, "custom-connector", "provider.quark.key.2", ORIGIN " " OTHER_KEY);
}

/** As on the one install there is: the plugin is switched on and nothing was ever added. */
static void takes_over_a_switch_alone(void) {
    kept_home kept;
    char told[4096];
    lay_out(&kept, 1);
    write_at(kept.portable, "settings.json", "{\"plugins\": {\"custom-provider\": {\"enabled\": true}}}");
    CHECK(take_over(&kept, told, sizeof told));
    expect_member(kept.portable, "settings.json", "\"custom-connector\":{\"enabled\":true}", "the switch alone");
    expect_file(kept.portable, "plugins/custom-connector/config.json", NULL);
}

static void says_what_it_could_not_read_and_leaves_it(void) {
    kept_home kept;
    char told[4096];
    lay_out_as_before(&kept, 1);
    write_at(kept.portable, "plugins/custom-provider/config.json", "{ broken");
    CHECK(!take_over(&kept, told, sizeof told));
    CHECK(strstr(told, "FAILED: settings") != NULL);
    expect_file(kept.portable, "plugins/custom-connector/config.json", NULL);
    expect_secret(&kept, "custom-connector", "provider.quark.key.1", ORIGIN " " KEY);
}

int main(void) {
    spisor_json_use_library_allocator();
    takes_over_everything_and_a_second_time_nothing(1);
    takes_over_everything_and_a_second_time_nothing(0);
    keeps_what_already_stands_under_the_new_name();
    takes_over_a_switch_alone();
    says_what_it_could_not_read_and_leaves_it();
    return check_summary("takeover_test");
}
