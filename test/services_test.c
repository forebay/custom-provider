/**
 * @file
 * services.json: every entry holds what services.schema.json lets it hold, the connector could serve it as it stands,
 * and its key goes nowhere but to the service.
 */

#include "connector_check.h"

#include "effort.h"
#include "provider_list.h"
#include "provider_origin.h"
#include "provider_rules.h"
#include "spisor/allocation.h"
#include "world.h"

#define FAULT_BYTES 256

typedef struct schema_fault {
    char said[FAULT_BYTES];
} schema_fault;

static int fault(schema_fault *found, const char *place, const char *why) {
    if (found->said[0] == '\0') {
        snprintf(found->said, sizeof found->said, "%.150s: %.80s", place, why);
    }
    return 0;
}

static int holds(const cJSON *schema, const cJSON *value, const char *place, schema_fault *found);

static int has_type(const char *type, const cJSON *value) {
    if (strcmp(type, "boolean") == 0) {
        return cJSON_IsBool(value);
    }
    if (strcmp(type, "object") == 0) {
        return cJSON_IsObject(value);
    }
    if (strcmp(type, "array") == 0) {
        return cJSON_IsArray(value);
    }
    if (strcmp(type, "integer") == 0) {
        return cJSON_IsNumber(value) && value->valuedouble == (double)(long long)value->valuedouble;
    }
    return strcmp(type, "string") == 0 && cJSON_IsString(value);
}

static int has_one_type(const cJSON *types, const cJSON *value) {
    const cJSON *type = NULL;
    int has = cJSON_IsString(types) && has_type(types->valuestring, value);
    cJSON_ArrayForEach(type, types) {
        has = has || has_type(type->valuestring, value);
    }
    return has;
}

static int is_one_of(const cJSON *choices, const cJSON *value) {
    const cJSON *choice = NULL;
    cJSON_ArrayForEach(choice, choices) {
        if (cJSON_Compare(choice, value, 1)) {
            return 1;
        }
    }
    return 0;
}

static int holds_items(const cJSON *items, const cJSON *value, const char *place, schema_fault *found) {
    const cJSON *item = NULL;
    int index = 0;
    cJSON_ArrayForEach(item, value) {
        char inside[FAULT_BYTES];
        snprintf(inside, sizeof inside, "%.200s[%d]", place, index++);
        if (!holds(items, item, inside, found)) {
            return 0;
        }
    }
    return 1;
}

static int holds_members(const cJSON *schema, const cJSON *value, const char *place, schema_fault *found) {
    const cJSON *properties = cJSON_GetObjectItemCaseSensitive(schema, "properties");
    const cJSON *item = NULL;
    cJSON_ArrayForEach(item, cJSON_GetObjectItemCaseSensitive(schema, "required")) {
        if (cJSON_GetObjectItemCaseSensitive(value, item->valuestring) == NULL) {
            return fault(found, place, item->valuestring);
        }
    }
    cJSON_ArrayForEach(item, value) {
        const cJSON *property = cJSON_GetObjectItemCaseSensitive(properties, item->string);
        char inside[FAULT_BYTES];
        snprintf(inside, sizeof inside, "%.150s.%.80s", place, item->string);
        if (property == NULL) {
            return fault(found, inside, "no such member");
        }
        if (!holds(property, item, inside, found)) {
            return 0;
        }
    }
    return 1;
}

static int holds_one(const cJSON *choices, const cJSON *value) {
    int held = 0;
    const cJSON *choice = NULL;
    cJSON_ArrayForEach(choice, choices) {
        schema_fault unheard = {""};
        held += holds(choice, value, "", &unheard);
    }
    return held == 1;
}

static int repeats_nothing(const cJSON *value) {
    const cJSON *item = NULL;
    cJSON_ArrayForEach(item, value) {
        for (const cJSON *later = item->next; later != NULL; later = later->next) {
            if (cJSON_Compare(item, later, 1)) {
                return 0;
            }
        }
    }
    return 1;
}

/** Whether `value` holds the one rule; `pattern` is held by the checks below, which say more than it. */
static int holds_rule(const cJSON *schema, const cJSON *rule, const cJSON *value, const char *place,
                      schema_fault *found) {
    const char *name = rule->string;
    if (strcmp(name, "type") == 0) {
        return has_one_type(rule, value) || fault(found, place, "not of its type");
    }
    if (strcmp(name, "enum") == 0) {
        return is_one_of(rule, value) || fault(found, place, "none of the choices");
    }
    if (strcmp(name, "const") == 0) {
        return cJSON_Compare(rule, value, 1) || fault(found, place, "not the one value");
    }
    if (strcmp(name, "properties") == 0) {
        return holds_members(schema, value, place, found);
    }
    if (strcmp(name, "items") == 0) {
        return holds_items(rule, value, place, found);
    }
    if (strcmp(name, "oneOf") == 0) {
        return holds_one(rule, value) || fault(found, place, "not exactly one of the shapes");
    }
    if (strcmp(name, "minItems") == 0) {
        return cJSON_GetArraySize(value) >= rule->valueint || fault(found, place, "too few");
    }
    if (strcmp(name, "uniqueItems") == 0) {
        return repeats_nothing(value) || fault(found, place, "one is there twice");
    }
    if (strcmp(name, "minLength") == 0) {
        return strlen(value->valuestring) >= (size_t)rule->valueint || fault(found, place, "too short");
    }
    if (strcmp(name, "maxLength") == 0) {
        return strlen(value->valuestring) <= (size_t)rule->valueint || fault(found, place, "too long");
    }
    if (strcmp(name, "minimum") == 0) {
        return value->valuedouble >= rule->valuedouble || fault(found, place, "too small");
    }
    if (strcmp(name, "maximum") == 0) {
        return value->valuedouble <= rule->valuedouble || fault(found, place, "too large");
    }
    static const char *const others[] = {"$schema", "title", "description", "required", "additionalProperties",
                                         "pattern"};
    for (size_t index = 0; index < sizeof others / sizeof *others; index++) {
        if (strcmp(name, others[index]) == 0) {
            return 1;
        }
    }
    return fault(found, name, "a rule this test does not know");
}

static int holds(const cJSON *schema, const cJSON *value, const char *place, schema_fault *found) {
    const cJSON *rule = NULL;
    cJSON_ArrayForEach(rule, schema) {
        if (!holds_rule(schema, rule, value, place, found)) {
            return 0;
        }
    }
    return 1;
}

static cJSON *read_json(const char *path) {
    char *text = check_read_text(path);
    cJSON *read = cJSON_Parse(text);
    CHECK(read != NULL);
    free(text);
    return read;
}

static const char *member_text(const cJSON *record, const char *name) {
    return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(record, name));
}

static void every_entry_has_the_schemas_shape(const cJSON *schema, const cJSON *services) {
    schema_fault found = {""};
    int held = holds(schema, services, "services", &found);
    if (!held) {
        fprintf(stderr, "%s\n", found.said);
    }
    CHECK(held);
}

static void the_schema_refuses(const cJSON *schema, const cJSON *services, const char *member, const char *value) {
    cJSON *changed = cJSON_Duplicate(services, 1);
    cJSON *entry = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(changed, "ready"), 0);
    cJSON_DeleteItemFromObjectCaseSensitive(entry, member);
    if (value != NULL) {
        CHECK(cJSON_AddItemToObject(entry, member, cJSON_Parse(value)));
    }
    schema_fault found = {""};
    CHECK(!holds(schema, changed, "services", &found));
    CHECK(found.said[0] != '\0');
    cJSON_Delete(changed);
}

/** The provider a user gets who picks the entry and changes nothing. */
static cJSON *provider_of(const cJSON *entry) {
    const cJSON *input = cJSON_GetObjectItemCaseSensitive(entry, "input");
    cJSON *made = cJSON_Duplicate(cJSON_GetObjectItemCaseSensitive(entry, "record"), 1);
    cJSON_AddStringToObject(made, "id", member_text(input, "provider"));
    cJSON_AddStringToObject(made, "baseUrl", member_text(input, "baseUrl"));
    cJSON_AddStringToObject(made, "format", member_text(input, "format"));
    cJSON *models = cJSON_Duplicate(cJSON_GetObjectItemCaseSensitive(entry, "models"), 1);
    cJSON *model = NULL;
    cJSON_ArrayForEach(model, models) {
        cJSON_DeleteItemFromObjectCaseSensitive(model, "marked");
    }
    if (cJSON_GetArraySize(models) == 0) {
        cJSON_AddItemToArray(models, cJSON_CreateString("one-the-service-lists"));
    }
    cJSON_AddItemToObject(made, "models", models);
    return made;
}

static void every_entry_can_be_served(const cJSON *entries) {
    connector_world world;
    world_open(&world);
    cJSON *providers = cJSON_CreateArray();
    const cJSON *entry = NULL;
    cJSON_ArrayForEach(entry, entries) {
        cJSON_AddItemToArray(providers, provider_of(entry));
    }
    spisor_value_tree setting = SPISOR_INIT(spisor_value_tree);
    CHECK(spisor_value_of_json(providers, &setting) == SPISOR_OK);
    provider_list list;
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    CHECK(provider_list_read(world.connector->hooks.http, NULL, &setting, &list, &refusal) == SPISOR_OK);
    CHECK(list.count == (size_t)cJSON_GetArraySize(entries));
    for (size_t index = 0; index < list.count; index++) {
        if (list.items[index].problem != NULL) {
            fprintf(stderr, "%s: %s\n", list.items[index].id, list.items[index].problem);
        }
        CHECK(list.items[index].problem == NULL);
    }
    provider_list_release(&list);
    cJSON_Delete(providers);
    world_close(&world);
}

/** The key goes along when the models are asked for, so the address must be the service's own. */
static void the_models_are_asked_for_where_the_key_goes_anyway(const cJSON *entries) {
    const cJSON *entry = NULL;
    cJSON_ArrayForEach(entry, entries) {
        const char *listed = member_text(cJSON_GetObjectItemCaseSensitive(entry, "modelsAt"), "url");
        char *asked = NULL;
        char *served = NULL;
        CHECK(provider_origin(member_text(cJSON_GetObjectItemCaseSensitive(entry, "input"), "baseUrl"), &served));
        CHECK(listed == NULL || provider_origin(listed, &asked));
        CHECK(served != NULL && (listed == NULL || (asked != NULL && strcmp(asked, served) == 0)));
        spisor_memory_release(asked);
        spisor_memory_release(served);
    }
}

/** A 401 refuses the key only beneath the provider's own address, so no other list may say that it checked one. */
static void a_key_is_checked_beneath_its_address_alone(const cJSON *entries) {
    const cJSON *entry = NULL;
    cJSON_ArrayForEach(entry, entries) {
        const cJSON *listed = cJSON_GetObjectItemCaseSensitive(entry, "modelsAt");
        const char *served = member_text(cJSON_GetObjectItemCaseSensitive(entry, "input"), "baseUrl");
        CHECK(cJSON_GetObjectItemCaseSensitive(listed, "checksKey") == NULL ||
              strncmp(member_text(listed, "url"), served, strlen(served)) == 0);
    }
}

static int names(const cJSON *list, const char *text) {
    const cJSON *item = NULL;
    cJSON_ArrayForEach(item, list) {
        if (strcmp(cJSON_GetStringValue(item), text) == 0) {
            return 1;
        }
    }
    return 0;
}

static void check_entry(const cJSON *entry) {
    const cJSON *models = cJSON_GetObjectItemCaseSensitive(entry, "models");
    const cJSON *model = NULL;
    int marked = 0;
    cJSON_ArrayForEach(model, models) {
        marked += cJSON_GetObjectItemCaseSensitive(model, "marked") != NULL;
    }
    CHECK(marked > 0 || cJSON_GetObjectItemCaseSensitive(entry, "modelsAt") != NULL);
    CHECK(names(cJSON_GetObjectItemCaseSensitive(entry, "withoutInputs"), "efforts"));
    const char *rule = member_text(cJSON_GetObjectItemCaseSensitive(entry, "accounts"), "rule");
    int is_told = strcmp(rule, "limited") == 0 || strcmp(rule, "forbidden") == 0;
    CHECK(is_told == (member_text(cJSON_GetObjectItemCaseSensitive(entry, "accounts"), "said") != NULL));
    const cJSON *source = NULL;
    cJSON_ArrayForEach(source, cJSON_GetObjectItemCaseSensitive(entry, "sources")) {
        const char *read = member_text(source, "read");
        CHECK(strncmp(member_text(source, "page"), "https://", 8) == 0);
        CHECK(strlen(read) == 10 && strspn(read, "0123456789-") == 10 && read[4] == '-' && read[7] == '-');
    }
}

static void every_entry_says_what_a_user_needs(const cJSON *entries) {
    const cJSON *entry = NULL;
    cJSON_ArrayForEach(entry, entries) {
        check_entry(entry);
    }
}

/** An en dash and an em dash both begin with these two bytes. */
static void no_text_holds_a_long_dash(void) {
    char *text = check_read_text(CUSTOM_CONNECTOR_SERVICES_PATH);
    CHECK(strstr(text, "\xE2\x80") == NULL && strstr(text, "\\u201") == NULL);
    free(text);
}

int main(void) {
    spisor_json_use_library_allocator();
    cJSON *schema = read_json(CUSTOM_CONNECTOR_SERVICES_SCHEMA_PATH);
    cJSON *services = read_json(CUSTOM_CONNECTOR_SERVICES_PATH);
    const cJSON *entries = cJSON_GetObjectItemCaseSensitive(services, "ready");
    every_entry_has_the_schemas_shape(schema, services);
    the_schema_refuses(schema, services, "sources", NULL);
    the_schema_refuses(schema, services, "price", "\"low\"");
    the_schema_refuses(schema, services, "models", "[{\"id\": \"a\", \"efforts\": [\"much\"]}]");
    the_schema_refuses(schema, services, "accounts", "{\"rule\": \"perhaps\"}");
    every_entry_can_be_served(entries);
    the_models_are_asked_for_where_the_key_goes_anyway(entries);
    a_key_is_checked_beneath_its_address_alone(entries);
    every_entry_says_what_a_user_needs(entries);
    the_schema_refuses(schema, services, "modelsAt", "{\"url\": \"https://a.example\", \"list\": \"a\", \"id\": \"a\", \"keyAs\": \"cookie\"}");
    no_text_holds_a_long_dash();
    cJSON_Delete(services);
    cJSON_Delete(schema);
    return 0;
}
