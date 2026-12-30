#ifndef CUSTOM_CONNECTOR_TEST_WORLD_H
#define CUSTOM_CONNECTOR_TEST_WORLD_H

/**
 * @file
 * The connector over forebay-library's real accounts and wire formats, linked from its objects, a fake http and fake
 * secrets, an accounts folder that does not exist yet, and the settings plugin.json defaults with a test's own laid
 * over them; the clock is the test's to set.
 */

#include "connector_check.h"

#include "fake_http.h"
#include "connector.h"
#include "scratch.h"
#include "spisor/json_allocation.h"
#include "spisor/json_value.h"

#define WORLD_PATH_BYTES 512
#define WORLD_LOG_BYTES 4096
#define WORLD_KEY "secret-key-123456"
#define WORLD_SECRETS 8
#define WORLD_SECRET_BYTES 512

/** Two providers of each format's own and one that is skipped. */
#define WORLD_PROVIDERS                                                                                             \
    "{\"providers\": ["                                                                                             \
    "{\"id\": \"open\", \"label\": \"Open\", \"baseUrl\": \"https://open.example/v1\", \"format\": \"openai\", "    \
    "\"models\": [\"small\"]}, "                                                                                    \
    "{\"id\": \"gem\", \"baseUrl\": \"https://gem.example/v1beta\", \"format\": \"gemini\", \"models\": [\"flash\"]}, " \
    "{\"id\": \"ant\", \"baseUrl\": \"https://ant.example/v1\", \"format\": \"anthropic\", \"models\": [\"opus\"]}, " \
    "{\"id\": \"broken\", \"baseUrl\": \"https://broken.example\", \"format\": \"openai\", \"models\": []}]}"

/** A provider that is reached in clear beside one that is not. */
#define WORLD_IN_CLEAR                                                                                              \
    "{\"providers\": ["                                                                                             \
    "{\"id\": \"open\", \"baseUrl\": \"http://192.168.0.2:8080/v1\", \"format\": \"openai\", "                     \
    "\"models\": [\"small\", \"large\"]}, "                                                                         \
    "{\"id\": \"ant\", \"baseUrl\": \"https://ant.example/v1\", \"format\": \"anthropic\", \"models\": [\"opus\"]}]}"

/** The text of services.json the next world is opened with, NULL for none. */
static const char *world_services = NULL;

static double world_clock = 1700000000000.0;

static inline double world_now(void) {
    return world_clock;
}

typedef struct world_secret {
    char name[128];
    char value[WORLD_SECRET_BYTES];
} world_secret;

typedef struct connector_world {
    char folder[WORLD_PATH_BYTES];
    char accounts_folder[WORLD_PATH_BYTES + 16];
    cJSON *settings;
    char log[WORLD_LOG_BYTES];
    world_secret secrets[WORLD_SECRETS];
    const char *refuse_secrets;
    /** The one secret refuse_secrets is about, NULL for all. */
    const char *refused_secret;
    /** Called on every use of the secrets, after what was asked was done, NULL for nothing. */
    void (*during_secrets)(void *data);
    void *during_secrets_data;
    weivel_standard_secrets secrets_definition;
    fake_http http;
    connector_hooks hooks;
    custom_connector *connector;
    const forebay_connector_definition *definition;
} connector_world;

/** Calls the test's hook, which does not hear of a use of its own. */
static inline void world_say_secrets_used(connector_world *world) {
    void (*during)(void *data) = world->during_secrets;
    if (during != NULL) {
        world->during_secrets = NULL;
        during(world->during_secrets_data);
        world->during_secrets = during;
    }
}

static inline world_secret *world_secret_named(connector_world *world, const char *name) {
    for (size_t index = 0; index < WORLD_SECRETS; index++) {
        if (strcmp(world->secrets[index].name, name) == 0) {
            return &world->secrets[index];
        }
    }
    return NULL;
}

static inline int world_refuses(const connector_world *world, const char *name) {
    return world->refuse_secrets != NULL && (world->refused_secret == NULL || strcmp(world->refused_secret, name) == 0);
}

static inline weivel_status world_refuse_secrets(const connector_world *world,
                                                 weivel_standard_service_refusal *refusal) {
    spisor_refusal filled = SPISOR_INIT(spisor_refusal);
    if (spisor_refuse(&filled, world->refuse_secrets, NULL) != SPISOR_REFUSED) {
        return WEIVEL_STATUS_OUT_OF_MEMORY;
    }
    refusal->detail = filled.detail;
    refusal->storage = filled.storage;
    return WEIVEL_STATUS_REFUSED;
}

static inline weivel_status world_remove_secret(void *context, const char *name,
                                                weivel_standard_service_refusal *refusal) {
    connector_world *world = context;
    world_secret *secret = world_secret_named(world, name);
    if (world_refuses(world, name)) {
        return world_refuse_secrets(world, refusal);
    }
    if (secret != NULL) {
        memset(secret, 0, sizeof *secret);
    }
    world_say_secrets_used(world);
    return WEIVEL_STATUS_OK;
}

static inline weivel_status world_get_secret(void *context, const char *name, weivel_standard_secret *answer,
                                             weivel_standard_service_refusal *refusal) {
    connector_world *world = context;
    const world_secret *secret = world_secret_named(world, name);
    if (world_refuses(world, name)) {
        return world_refuse_secrets(world, refusal);
    }
    if (secret == NULL) {
        return WEIVEL_STATUS_NONE;
    }
    char *value = spisor_memory_duplicate_text(secret->value);
    if (value == NULL) {
        return WEIVEL_STATUS_OUT_OF_MEMORY;
    }
    world_say_secrets_used(world);
    answer->bytes = (const uint8_t *)value;
    answer->length = strlen(value);
    answer->storage = value;
    return WEIVEL_STATUS_OK;
}

static inline weivel_status world_set_secret(void *context, const char *name, const uint8_t *bytes, size_t length,
                                             weivel_standard_service_refusal *refusal) {
    connector_world *world = context;
    world_secret *secret = world_secret_named(world, name);
    if (world_refuses(world, name)) {
        return world_refuse_secrets(world, refusal);
    }
    secret = secret != NULL ? secret : world_secret_named(world, "");
    CHECK(secret != NULL);
    snprintf(secret->name, sizeof secret->name, "%s", name);
    snprintf(secret->value, sizeof secret->value, "%.*s", (int)length, (const char *)bytes);
    world_say_secrets_used(world);
    return WEIVEL_STATUS_OK;
}

static inline void world_release_secret(void *context, weivel_standard_secret *secret) {
    (void)context;
    spisor_memory_release(secret->storage);
    secret->bytes = NULL;
    secret->length = 0;
    secret->storage = NULL;
}

static inline void world_release_secrets_refusal(void *context, weivel_standard_service_refusal *refusal) {
    (void)context;
    spisor_memory_release(refusal->storage);
    refusal->detail = NULL;
    refusal->storage = NULL;
}

static inline void world_log(void *data, connector_log_level level, const char *line) {
    connector_world *world = data;
    size_t used = strlen(world->log);
    snprintf(world->log + used, sizeof world->log - used, "%s %s\n", level == CONNECTOR_LOG_WARNING ? "warn" : "info",
             line);
}

static inline spisor_status world_read_setting(void *data, const char *key, spisor_value_tree *tree) {
    const connector_world *world = data;
    const cJSON *value = cJSON_GetObjectItemCaseSensitive(world->settings, key);
    return value == NULL ? SPISOR_OK : spisor_value_of_json(value, tree);
}

static inline cJSON *manifest_defaults(void) {
    char *text = check_read_text(CUSTOM_CONNECTOR_MANIFEST_PATH);
    cJSON *manifest = text == NULL ? NULL : cJSON_Parse(text);
    free(text);
    cJSON *config = cJSON_GetObjectItemCaseSensitive(manifest, "config");
    cJSON *defaults = cJSON_DetachItemFromObjectCaseSensitive(config, "defaults");
    cJSON_Delete(manifest);
    CHECK(defaults != NULL);
    return defaults;
}

static inline void world_write(const char *path, const char *text) {
    FILE *file = fopen(path, "wb");
    CHECK(file != NULL);
    if (file != NULL) {
        fputs(text, file);
        fclose(file);
    }
}

/** Lays `overrides`, a JSON object's text, over the world's settings. */
static inline void world_set(connector_world *world, const char *overrides) {
    cJSON *laid = cJSON_Parse(overrides);
    CHECK(laid != NULL);
    const cJSON *member;
    cJSON_ArrayForEach(member, laid) {
        cJSON_DeleteItemFromObjectCaseSensitive(world->settings, member->string);
        cJSON_AddItemToObject(world->settings, member->string, cJSON_Duplicate(member, 1));
    }
    cJSON_Delete(laid);
}

/** Stores the key as the set-key action does, after the origin of the provider's base url. */
static inline void world_give_key(connector_world *world, const char *id, const char *key) {
    char name[128];
    char value[WORLD_SECRET_BYTES] = "";
    const cJSON *item;
    cJSON_ArrayForEach(item, cJSON_GetObjectItemCaseSensitive(world->settings, "providers")) {
        if (strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(item, "id")), id) == 0) {
            const char *url = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(item, "baseUrl"));
            const char *host = strstr(url, "://") + 3;
            snprintf(value, sizeof value, "%.*s %s", (int)(host - url + (int)strcspn(host, "/")), url, key);
        }
    }
    CHECK(value[0] != '\0');
    snprintf(name, sizeof name, "provider.%s.key.1", id);
    CHECK(world_set_secret(world, name, (const uint8_t *)value, strlen(value), NULL) == WEIVEL_STATUS_OK);
}

static inline void world_describe_secrets(connector_world *world) {
    weivel_standard_secrets *secrets = &world->secrets_definition;
    secrets->size = (uint32_t)sizeof *secrets;
    secrets->context = world;
    secrets->remove = world_remove_secret;
    secrets->get = world_get_secret;
    secrets->set = world_set_secret;
    secrets->release_secret = world_release_secret;
    secrets->release_refusal = world_release_secrets_refusal;
}

/** A world configured with WORLD_PROVIDERS, the three usable ones each with WORLD_KEY. */
static inline void world_open(connector_world *world) {
    memset(world, 0, sizeof *world);
    scratch_folder(world->folder, sizeof world->folder);
    snprintf(world->accounts_folder, sizeof world->accounts_folder, "%s/accounts", world->folder);
    world->settings = manifest_defaults();
    world_set(world, WORLD_PROVIDERS);
    fake_http_open(&world->http);
    world_describe_secrets(world);
    world_give_key(world, "open", WORLD_KEY);
    world_give_key(world, "gem", WORLD_KEY);
    world_give_key(world, "ant", WORLD_KEY);
    world->hooks.http = &world->http.definition;
    world->hooks.formats.openai = forebay_openai_definition_of();
    world->hooks.formats.responses = forebay_responses_definition_of();
    world->hooks.formats.gemini = forebay_gemini_definition_of();
    world->hooks.formats.anthropic = forebay_anthropic_definition_of();
    world->hooks.accounts.service = forebay_accounts_definition_of();
    world->hooks.accounts.folder = world->accounts_folder;
    world->hooks.secrets = &world->secrets_definition;
    world->hooks.settings.data = world;
    world->hooks.settings.read = world_read_setting;
    world->hooks.services = world_services;
    world->hooks.now = world_now;
    world->hooks.log = world_log;
    world->hooks.log_data = world;
    world->connector = custom_connector_open(&world->hooks);
    CHECK(world->connector != NULL);
    world->definition = &world->connector->definition;
}

static inline void world_expect_nothing_held(const connector_world *world, const char *label) {
    const fake_http *http = &world->http;
    if (http->live_responses != 0 || http->live_bodies != 0 || http->live_chunks != 0 || http->live_cancels != 0) {
        check_fail(label, "left %d responses, %d bodies, %d chunks and %d cancels held", http->live_responses, http->live_bodies,
                   http->live_chunks, http->live_cancels);
    }
}

static inline void world_close(connector_world *world) {
    world_expect_nothing_held(world, "closing a world");
    CHECK(strstr(world->log, WORLD_KEY) == NULL);
    custom_connector_close(world->connector);
    cJSON_Delete(world->settings);
}

/** What the next open is answered with: `status` and the body's chunks. */
static inline void world_script(connector_world *world, int64_t status, const char *const *chunks, size_t count) {
    memset(&world->http.script, 0, sizeof world->http.script);
    world->http.script.status = status;
    world->http.script.chunks = chunks;
    world->http.script.chunk_count = count;
}

/** One user message asking for `model`; its parts live in `request`. */
typedef struct asked_request {
    forebay_ir_request request;
    forebay_ir_message message;
    forebay_ir_block block;
} asked_request;

static inline void ask_for(asked_request *asked, const char *model, uint32_t stream) {
    memset(asked, 0, sizeof *asked);
    asked->block.kind = FOREBAY_IR_BLOCK_TEXT;
    asked->block.text = "Hello?";
    asked->message.role = "user";
    asked->message.content = &asked->block;
    asked->message.content_count = 1;
    asked->request.size = (uint32_t)sizeof asked->request;
    asked->request.model = model;
    asked->request.messages = &asked->message;
    asked->request.message_count = 1;
    asked->request.stream = stream;
    asked->request.has_max_tokens = 1;
    asked->request.max_tokens = 64;
}

static inline spisor_status world_handle(connector_world *world, const char *model, uint32_t stream, uint64_t token,
                                         forebay_connector_handle_answer *answer) {
    asked_request asked;
    forebay_connector_handle_argument argument = SPISOR_INIT(forebay_connector_handle_argument);
    forebay_connector_handle_answer empty = SPISOR_INIT(forebay_connector_handle_answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    ask_for(&asked, model, stream);
    argument.request = &asked.request;
    argument.token = token;
    *answer = empty;
    spisor_status status = world->definition->handle(world->definition->context, &argument, answer, &refusal);
    world->definition->release_refusal(world->definition->context, &refusal);
    return status;
}

static inline void world_release(connector_world *world, forebay_connector_handle_answer *answer) {
    world->definition->release_handle_answer(world->definition->context, answer);
}

static inline void world_cancel(connector_world *world, uint64_t token) {
    forebay_connector_cancel_argument cancel = SPISOR_INIT(forebay_connector_cancel_argument);
    cancel.token = token;
    CHECK(world->definition->cancel(world->definition->context, &cancel, NULL) == SPISOR_OK);
}

#define OPENAI_WHOLE                                                                                               \
    "{\"id\":\"r1\",\"model\":\"small-1\",\"choices\":[{\"index\":0,\"message\":{\"role\":\"assistant\","            \
    "\"content\":\"Hi there\"},\"finish_reason\":\"stop\"}],\"usage\":{\"prompt_tokens\":3,\"completion_tokens\":2}}"
#define GEMINI_WHOLE                                                                                               \
    "{\"responseId\":\"r2\",\"modelVersion\":\"flash-1\",\"candidates\":[{\"content\":{\"role\":\"model\","          \
    "\"parts\":[{\"text\":\"Hi there\"}]},\"finishReason\":\"STOP\"}]}"
#define ANTHROPIC_WHOLE                                                                                            \
    "{\"id\":\"r3\",\"type\":\"message\",\"role\":\"assistant\",\"model\":\"opus-1\","                              \
    "\"content\":[{\"type\":\"text\",\"text\":\"Hi there\"}],\"stop_reason\":\"end_turn\","                          \
    "\"usage\":{\"input_tokens\":3,\"output_tokens\":2}}"

#define RESPONSES_WHOLE                                                                                            \
    "{\"id\":\"r4\",\"object\":\"response\",\"status\":\"completed\",\"error\":null,\"model\":\"large-1\",\"output\":["  \
    "{\"id\":\"m1\",\"type\":\"message\",\"role\":\"assistant\",\"status\":\"completed\",\"content\":["                      \
    "{\"type\":\"output_text\",\"text\":\"Hi there\",\"annotations\":[]}]}],\"usage\":{\"input_tokens\":3,\"output_tokens\":2}}"

#define OPENAI_STREAM_START "data: {\"id\":\"r1\",\"model\":\"small-1\",\"choices\":[{\"index\":0,\"delta\":{\"role\":\"assistant\",\"con"
#define OPENAI_STREAM_REST                                                                                         \
    "tent\":\"Hi\"}}]}\n\ndata: {\"id\":\"r1\",\"choices\":[{\"index\":0,\"delta\":{\"content\":\" there\"}}]}\n\n"
#define OPENAI_STREAM_END                                                                                          \
    "data: {\"id\":\"r1\",\"choices\":[{\"index\":0,\"delta\":{},\"finish_reason\":\"stop\"}]}\n\ndata: [DONE]\n\n"

static const char *const OPENAI_STREAM[] = {OPENAI_STREAM_START, OPENAI_STREAM_REST, OPENAI_STREAM_END};

#endif
