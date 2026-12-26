/**
 * @file
 * Adding a provider asks for its models before anything is saved, and a second account is asked about where the service's
 * terms speak against it.
 */

#include "answers.h"

#include "plugin_keys.h"

#define LISTED_AT "\"modelsAt\": {\"url\": \"https://quark.example/v1/list\", \"checksKey\": true, \"list\": \"data\", \"id\": \"id\", \"name\": \"title\", " \
                  "\"context\": \"limit.context\", \"output\": \"limit.output\", \"efforts\": \"think.levels\", "                    \
                  "\"only\": {\"path\": \"kinds\", \"holds\": \"chat\"}, \"next\": {\"path\": \"after\", \"parameter\": \"page\"}}, "
#define MODELS "\"models\": [{\"id\": \"old\", \"context\": 1000}, {\"id\": \"good\", \"context\": 2000, \"output\": 300, "    \
               "\"efforts\": [\"low\"], \"marked\": true}]"

static const char SERVICES[] =
    "{\"ready\": [{\"id\": \"quark\", \"input\": {\"baseUrl\": \"https://quark.example/v1\"}, " LISTED_AT MODELS ", \"accounts\": {\"rule\": \"forbidden\", \"said\": \"One each.\"}}, "
    "{\"id\": \"silent\", " MODELS ", \"accounts\": {\"rule\": \"not stated\"}}, "
    "{\"id\": \"local\", \"withoutInputs\": [\"key\"], \"modelsAt\": {\"url\": \"https://local.example/v1/models\", "
    "\"list\": \"data\", \"id\": \"id\"}, \"models\": [], \"whenSilent\": \"start it on this PC\", "
    "\"accounts\": {\"rule\": \"none\"}}, "
    "{\"id\": \"beside\", \"modelsAt\": {\"url\": \"https://beside.example/list\", \"keyAs\": \"bearer\", \"list\": \"data\", "
    "\"id\": \"id\"}, " MODELS ", \"accounts\": {\"rule\": \"not stated\"}}]}";

#define PROVIDER(id, url, format, more)                                                                                     \
    "{\"providers\": [{\"id\": \"" id "\", \"baseUrl\": \"" url "\", \"format\": \"" format "\"" more "}]}"
#define QUARK PROVIDER("q", "https://quark.example/v1/", "openai", ", \"label\": \"Quark\", \"service\": \"quark\"")
#define SILENT PROVIDER("s", "https://silent.example/v1", "openai", ", \"service\": \"silent\"")
#define LOCAL(more) PROVIDER("l", "https://local.example/v1", "openai", ", \"service\": \"local\"" more)
#define FREE PROVIDER("f", "https://free.example/v1/", "openai", "")

typedef struct input {
    const char *provider;
    const char *base_url;
    const char *key;
    const char *agree;
    int has_models;
} input;

static void add_text(weivel_standard_value *arguments, weivel_standard_entry *entries, const char *name, const char *text) {
    if (text != NULL) {
        weivel_standard_entry *entry = &entries[arguments->count++];
        entry->key = name;
        entry->key_length = strlen(name);
        entry->value.kind = WEIVEL_STANDARD_VALUE_TEXT;
        entry->value.text = text;
        entry->value.length = strlen(text);
    }
}

/** What the method answers as JSON, `failed: <why>` when it fails; freed with cJSON_free. */
static char *said_by(connector_world *world, const char *method, input given) {
    weivel_standard_entry entries[5];
    weivel_standard_value arguments;
    weivel_c_operation_answer answer = WEIVEL_INIT(weivel_c_operation_answer);
    plugin_keys keys;
    char *said = NULL;
    memset(entries, 0, sizeof entries);
    memset(&arguments, 0, sizeof arguments);
    arguments.kind = WEIVEL_STANDARD_VALUE_RECORD;
    arguments.entries = entries;
    add_text(&arguments, entries, "provider", given.provider);
    add_text(&arguments, entries, "baseUrl", given.base_url);
    add_text(&arguments, entries, "key", given.key);
    add_text(&arguments, entries, "agree", given.agree);
    if (given.has_models) {
        entries[arguments.count].key = "models";
        entries[arguments.count].key_length = strlen("models");
        entries[arguments.count++].value.kind = WEIVEL_STANDARD_VALUE_LIST;
    }
    plugin_keys_describe(&keys, world->connector);
    for (size_t index = 0; index < PLUGIN_KEYS_COUNT; index++) {
        const weivel_c_operation *operation = &keys.operations[index];
        if (strcmp(operation->name, method) != 0) {
            continue;
        }
        if (operation->call(operation->data, &arguments, &answer) == WEIVEL_C_STATUS_OK) {
            cJSON *result = NULL;
            CHECK(spisor_json_of_value((const spisor_value *)&answer.result, &result) == SPISOR_OK);
            said = cJSON_PrintUnformatted(result);
            cJSON_Delete(result);
        } else {
            char line[1024];
            snprintf(line, sizeof line, "failed: %s", answer.reason);
            said = spisor_memory_duplicate_text(line);
        }
        answer.release(answer.release_data, &answer);
    }
    CHECK(said != NULL && strstr(said, WORLD_KEY) == NULL);
    return said;
}

static void expect(connector_world *world, const char *method, input given, const char *expected) {
    char *said = said_by(world, method, given);
    if (strcmp(said, expected) != 0) {
        check_fail(expected, "answered %s", said);
    }
    cJSON_free(said);
}

static size_t secrets_kept(const connector_world *world) {
    size_t kept = 0;
    for (size_t index = 0; index < WORLD_SECRETS; index++) {
        kept += world->secrets[index].name[0] != '\0';
    }
    return kept;
}

static void open_with(connector_world *world, const char *providers) {
    world_services = SERVICES;
    world_open(world);
    world_set(world, providers);
}

/** The providers as they stand while their user is asked, in no list the user knows. */
static void open_asking(connector_world *world, const char *providers) {
    char asked[1024];
    CHECK(strncmp(providers, "{\"providers\"", 12) == 0);
    snprintf(asked, sizeof asked, "{\"asked\"%s", providers + 12);
    open_with(world, "{\"providers\": []}");
    world_set(world, asked);
}

static void answer_with_body(connector_world *world, int64_t status, const char *const *body) {
    world_script(world, status, body, body == NULL ? 0 : 1);
}

#define ASK(say, choices) "{\"ask\":{\"input\":\"models\",\"say\":\"" say "\"" choices "}}"
#define KNOWN ",\"choices\":[{\"value\":\"good\",\"label\":\"good\",\"marked\":true},{\"value\":\"old\",\"label\":\"old\"}]"

static const input NEW_QUARK = {"q", "https://quark.example/v1/", WORLD_KEY, NULL, 0};
static const input NEW_SILENT = {"s", "https://silent.example/v1", WORLD_KEY, NULL, 0};
static const input NEW_FREE = {"f", "https://free.example/v1/", WORLD_KEY, NULL, 0};

/** A model the entry holds goes by its id, so a later entry corrects its sizes, and any other with what the service says. */
static void a_service_is_asked_for_its_models_and_nothing_is_saved(void) {
    static const char *const BODY[] = {
        "{\"data\": [{\"id\": \"old\", \"kinds\": [\"chat\"], \"limit\": {\"context\": 5}}, "
        "{\"id\": \"new\", \"title\": \"New One\", \"kinds\": [\"embed\", \"chat\"], \"limit\": {\"context\": 64000, \"output\": null}, "
        "\"think\": {\"levels\": [\"max\", \"huge\", \"low\"]}}, "
        "{\"id\": \"plain\", \"kinds\": \"chat\"}, {\"id\": \"pictures\", \"kinds\": [\"image\"]}, {\"id\": \"unsaid\"}, "
        "{\"id\": \"good\", \"kinds\": [\"chat\"]}, {\"id\": \"plain\", \"kinds\": [\"chat\"]}, {\"kinds\": [\"chat\"]}, 7]}"};
    connector_world world;
    open_asking(&world, QUARK);
    size_t kept = secrets_kept(&world);
    answer_with_body(&world, 200, BODY);
    expect(&world, "set", NEW_QUARK,
           ASK("Which models of Quark do you want to use?",
               ",\"choices\":[{\"value\":\"good\",\"label\":\"good\",\"marked\":true},{\"value\":\"old\",\"label\":\"old\"},"
               "{\"value\":{\"id\":\"new\",\"context\":64000,\"efforts\":[\"low\",\"max\"]},\"label\":\"new\",\"said\":\"New One\"},"
               "{\"value\":\"plain\",\"label\":\"plain\"}]"));
    CHECK(strcmp(world.http.url, "GET https://quark.example/v1/list") == 0);
    CHECK(strcmp(world.http.secret_line, "Authorization: Bearer " WORLD_KEY) == 0);
    CHECK(world.http.opened == 1 && world.http.body[0] == '\0');
    CHECK(secrets_kept(&world) == kept);
    world_close(&world);
}

static void a_further_page_is_asked_for_until_one_brings_nothing_new(void) {
    static const char *const BODY[] = {"{\"data\": [{\"id\": \"a\", \"kinds\": \"chat\"}], \"after\": \"x/1=\"}"};
    connector_world world;
    open_asking(&world, QUARK);
    answer_with_body(&world, 200, BODY);
    expect(&world, "set", NEW_QUARK,
           ASK("Which models of Quark do you want to use?", ",\"choices\":[{\"value\":\"a\",\"label\":\"a\"}]"));
    CHECK(strcmp(world.http.url, "GET https://quark.example/v1/list?page=x%2F1%3D") == 0 && world.http.opened == 2);
    world_close(&world);
}

static void the_known_ones_stand_in_when_the_service_does_not_say(void) {
    static const char *const NO_LIST[] = {"<html>"};
    static const char *const EMPTY[] = {"{\"data\": []}"};
    connector_world world;
    open_asking(&world, QUARK);
    answer_with_body(&world, 500, NULL);
    expect(&world, "set", NEW_QUARK,
           ASK("Quark did not say which models it has: it answered with status 500. Its key could not be checked. These are known; which do you want to use?", KNOWN));
    const char *const *bodies[] = {NO_LIST, EMPTY};
    for (size_t index = 0; index < 2; index++) {
        answer_with_body(&world, 200, bodies[index]);
        expect(&world, "set", NEW_QUARK,
               ASK("Quark did not say which models it has: its answer lists none that can be used here. Its key could not be checked. "
                   "These are known; which do you want to use?", KNOWN));
    }
    world_script(&world, 200, NULL, 0);
    world.http.script.refuse_open = "no such host";
    expect(&world, "set", NEW_QUARK,
           ASK("Quark did not say which models it has: no such host. Its key could not be checked. These are known; which do you want to use?", KNOWN));
    world_close(&world);
}

static void a_service_that_lists_none_is_not_asked(void) {
    connector_world world;
    open_asking(&world, SILENT);
    expect(&world, "set", NEW_SILENT, ASK("Which models of s do you want to use?", KNOWN));
    CHECK(world.http.opened == 0);
    world_close(&world);
}

static void a_refused_key_is_told_before_anything_is_saved(void) {
    connector_world world;
    open_asking(&world, QUARK);
    size_t kept = secrets_kept(&world);
    answer_with_body(&world, 401, NULL);
    expect(&world, "set", NEW_QUARK,
           "failed: q does not accept the key: check that the whole key was copied and that it is one for this service, then send it "
           "again");
    CHECK(secrets_kept(&world) == kept);
    world_close(&world);
}

/** The user may have changed the address, and their key is for that one. */
static void the_key_goes_to_the_provider_s_own_host_alone(void) {
    static const char *const BODY[] = {"{\"data\": [{\"id\": \"a\"}]}"};
    connector_world world;
    open_asking(&world, PROVIDER("q", "https://other.example/v1", "openai", ", \"service\": \"quark\""));
    answer_with_body(&world, 200, BODY);
    input moved = NEW_QUARK;
    moved.base_url = "https://other.example/v1";
    expect(&world, "set", moved, ASK("Which models of q do you want to use?", ",\"choices\":[{\"value\":\"a\",\"label\":\"a\"}]"));
    CHECK(strcmp(world.http.url, "GET https://other.example/v1/models") == 0);
    world_close(&world);
}

static void a_provider_of_no_service_is_asked_the_way_of_its_format(void) {
    static const char *const OPENAI[] = {"{\"data\": [{\"id\": \"a\"}, {\"id\": \"b c\"}]}"};
    static const char *const GEMINI[] = {
        "{\"models\": [{\"name\": \"models/g-1\", \"displayName\": \"G 1\", \"inputTokenLimit\": 10, \"outputTokenLimit\": 5}, "
        "{\"name\": \"models/g/2\"}]}"};
    connector_world world;
    open_asking(&world, FREE);
    answer_with_body(&world, 200, OPENAI);
    expect(&world, "set", NEW_FREE, ASK("Which models of f do you want to use?", ",\"choices\":[{\"value\":\"a\",\"label\":\"a\"}]"));
    CHECK(strcmp(world.http.url, "GET https://free.example/v1/models") == 0);
    answer_with_body(&world, 404, NULL);
    expect(&world, "set", NEW_FREE,
           ASK("f did not say which models it has: it answered with status 404. Its key could not be checked. Type their names as "
               "it spells them, with commas between them.", ""));
    world_close(&world);
    open_asking(&world, PROVIDER("f", "https://free.example/v1/", "gemini", ""));
    answer_with_body(&world, 200, GEMINI);
    expect(&world, "set", NEW_FREE,
           ASK("Which models of f do you want to use?",
               ",\"choices\":[{\"value\":{\"id\":\"g-1\",\"context\":10,\"output\":5},\"label\":\"g-1\",\"said\":\"G 1\"}]"));
    CHECK(strcmp(world.http.secret_line, "x-goog-api-key: " WORLD_KEY) == 0);
    world_close(&world);
}

static void nothing_is_sent_for_an_provider_that_cannot_be_used_or_a_missing_key(void) {
    connector_world world;
    open_asking(&world, PROVIDER("f", "https://free.example/v1/?a", "openai", ""));
    char *said = said_by(&world, "set", NEW_FREE);
    CHECK(strstr(said, "failed: the provider f cannot be used: base URL may not carry a query") == said);
    cJSON_free(said);
    world_close(&world);
    open_asking(&world, QUARK);
    input without = NEW_QUARK;
    without.key = NULL;
    expect(&world, "set", without, "failed: the key is missing: give the key of an account there");
    without.key = "two words";
    said = said_by(&world, "set", without);
    CHECK(strstr(said, "failed: the key is empty or holds a character") == said && strstr(said, "two words") == NULL);
    cJSON_free(said);
    CHECK(world.http.opened == 0);
    world_close(&world);
}

static void a_service_without_accounts_needs_no_key(void) {
    static const char *const BODY[] = {"{\"data\": [{\"id\": \"a\"}]}"};
    connector_world world;
    open_asking(&world, LOCAL(""));
    answer_with_body(&world, 200, BODY);
    input local = {"l", "https://local.example/v1", NULL, NULL, 0};
    expect(&world, "set", local, ASK("Which models of l do you want to use?", ",\"choices\":[{\"value\":\"a\",\"label\":\"a\"}]"));
    local.has_models = 1;
    world_set(&world, LOCAL(", \"models\": [\"a\"]"));
    expect(&world, "set", local, "{\"provider\":\"l\",\"hasKey\":true}");
    expect_served(&world, "l/a", OPENAI_WHOLE);
    world_close(&world);
}

static void a_second_account_is_asked_about_where_the_terms_speak_against_it(void) {
    connector_world world;
    open_with(&world, PROVIDER("q", "https://quark.example/v1", "openai", ", \"service\": \"quark\", \"models\": [\"a\"]"));
    input first = {"q", NULL, "first-key-123456", NULL, 0};
    input second = {"q", NULL, "second-key-123456", NULL, 0};
    expect(&world, "add", first, "{\"account\":\"1\",\"provider\":\"q\",\"hasKey\":true}");
    size_t kept = secrets_kept(&world);
    expect(&world, "add", second, "{\"ask\":{\"input\":\"agree\",\"say\":\"One each. Add another one all the same?\"}}");
    CHECK(secrets_kept(&world) == kept);
    second.agree = "yes";
    expect(&world, "add", second, "{\"account\":\"2\",\"provider\":\"q\",\"hasKey\":true}");
    world_set(&world, PROVIDER("s", "https://silent.example/v1", "openai", ", \"service\": \"silent\", \"models\": [\"a\"]"));
    first.provider = "s";
    second.provider = "s";
    second.agree = NULL;
    expect(&world, "add", first, "{\"account\":\"1\",\"provider\":\"s\",\"hasKey\":true}");
    expect(&world, "add", second, "{\"account\":\"2\",\"provider\":\"s\",\"hasKey\":true}");
    world_close(&world);
}

static cJSON *sizes_of(connector_world *world) {
    forebay_connector_models_answer catalog = SPISOR_INIT(forebay_connector_models_answer);
    CHECK(world->definition->models(world->definition->context, &catalog, NULL) == SPISOR_OK);
    cJSON *sizes = cJSON_CreateArray();
    for (size_t index = 0; index < catalog.model_count; index++) {
        cJSON_AddItemToArray(sizes, cJSON_CreateNumber((double)catalog.models[index].context));
        cJSON_AddItemToArray(sizes, cJSON_CreateNumber((double)catalog.models[index].output));
    }
    world->definition->release_models_answer(world->definition->context, &catalog);
    return sizes;
}

/** Each model's window and most output: the user's own word, else the provider's, else the entry's. */
static void an_entry_s_sizes_count_where_the_user_names_none(void) {
    connector_world world;
    open_with(&world, PROVIDER("q", "https://quark.example/v1", "openai",
                               ", \"service\": \"quark\", \"output\": 7, \"models\": [\"good\", {\"id\": \"old\", \"context\": 9}, \"x\"]"));
    cJSON *sizes = sizes_of(&world);
    char *said = cJSON_PrintUnformatted(sizes);
    CHECK(strcmp(said, "[2000,7,9,7,0,7]") == 0);
    cJSON_free(said);
    cJSON_Delete(sizes);
    world_close(&world);
}

static void expect_offer(connector_world *world, const char *address, int is_offered) {
    char providers[256];
    snprintf(providers, sizeof providers, "{\"providers\": [{\"id\": \"open\", \"baseUrl\": \"%s\", \"format\": \"openai\", "
             "\"service\": \"quark\", \"models\": [\"small\"]}]}", address);
    world_set(world, providers);
    world_give_key(world, "open", WORLD_KEY);
    char *said = said_by(world, "list", (input){NULL, NULL, NULL, NULL, 0});
    CHECK((strstr(said, "another address for it now, https://quark.example/v1;") != NULL) == is_offered);
    CHECK(strstr(said, "\"state\":\"ready\"") != NULL);
    cJSON_free(said);
    expect_served(world, "open/small", OPENAI_WHOLE);
    CHECK(strstr(world->http.url, address) != NULL);
}

/** The key keeps going where its user sent it. */
static void an_address_that_changed_in_the_list_is_offered_and_not_taken(void) {
    connector_world world;
    open_with(&world, QUARK);
    expect_offer(&world, "https://old.example/v1", 1);
    expect_offer(&world, "https://quark.example/v1", 0);
    world_close(&world);
}

/** A 403 is what a country or a model that is not served gets, and a 401 beside the provider's own address may be the list's. */
static void only_a_401_of_the_provider_s_own_address_refuses_the_key(void) {
    connector_world world;
    open_asking(&world, QUARK);
    answer_with_body(&world, 403, NULL);
    expect(&world, "set", NEW_QUARK,
           ASK("Quark did not say which models it has: it answered with status 403. Its key could not be checked. These are known; which "
               "do you want to use?", KNOWN));
    world_close(&world);
    open_asking(&world, PROVIDER("b", "https://beside.example/anthropic/v1", "anthropic", ", \"service\": \"beside\""));
    answer_with_body(&world, 401, NULL);
    const input beside = {"b", "https://beside.example/anthropic/v1", WORLD_KEY, NULL, 0};
    expect(&world, "set", beside,
           ASK("b did not say which models it has: it answered with status 401. Its key could not be checked. These are known; which do "
               "you want to use?", KNOWN));
    CHECK(strcmp(world.http.secret_line, "Authorization: Bearer " WORLD_KEY) == 0);
    world_close(&world);
}

static void a_service_that_is_silent_says_what_to_start(void) {
    connector_world world;
    open_asking(&world, LOCAL(""));
    world_script(&world, 200, NULL, 0);
    world.http.script.refuse_open = "connection refused";
    const input local = {"l", "https://local.example/v1", NULL, NULL, 0};
    expect(&world, "set", local, "failed: l does not answer: start it on this PC");
    world_close(&world);
}

#define ONLY_A_PART " This is only the first part of its list; a model that is not in it can be typed."
#define MANY 6000

/** The body of a list of MANY models, the last id over long; freed by the caller. */
static char *many_models(void) {
    size_t capacity = MANY * 32 + 600;
    char *body = spisor_memory_allocate(capacity);
    size_t used = (size_t)snprintf(body, capacity, "{\"data\": [{\"id\": \"%0300d\"}", 1);
    for (int index = 0; index < MANY; index++) {
        used += (size_t)snprintf(body + used, capacity - used, ", {\"id\": \"m-%d\"}", index);
    }
    snprintf(body + used, capacity - used, "]}");
    return body;
}

static void a_list_without_an_end_is_cut_and_says_so(void) {
    connector_world world;
    open_asking(&world, FREE);
    char *body = many_models();
    const char *const BODY[] = {body};
    answer_with_body(&world, 200, BODY);
    char *said = said_by(&world, "set", NEW_FREE);
    CHECK(strstr(said, "Which models of f do you want to use?" ONLY_A_PART) != NULL);
    CHECK(strstr(said, "\"m-0\"") != NULL && strstr(said, "\"m-4999\"") != NULL && strstr(said, "\"m-5000\"") == NULL);
    CHECK(strstr(said, "00000000") == NULL);
    cJSON_free(said);
    spisor_memory_release(body);
    world_close(&world);
}

/** Ten milliseconds pass whenever somebody looks. */
static double hurrying_clock(void) {
    static double now = 0;
    return now += 10;
}

static void reading_a_list_ends_with_the_time_for_it(void) {
    connector_world world;
    open_asking(&world, FREE);
    char *body = many_models();
    const char *const BODY[] = {body};
    answer_with_body(&world, 200, BODY);
    world.connector->hooks.now = hurrying_clock;
    char *said = said_by(&world, "set", NEW_FREE);
    CHECK(strstr(said, "do you want to use?" ONLY_A_PART) != NULL);
    CHECK(strstr(said, "\"m-0\"") != NULL && strstr(said, "\"m-3000\"") == NULL);
    cJSON_free(said);
    spisor_memory_release(body);
    world_close(&world);
}

static void a_list_whose_further_page_fails_says_that_it_is_a_part(void) {
    static const char *const PAGE[] = {"{\"data\": [{\"id\": \"a\", \"kinds\": \"chat\"}], \"after\": \"x\"}"};
    static const fake_script FAILS = {.status = 500};
    connector_world world;
    open_asking(&world, QUARK);
    answer_with_body(&world, 200, PAGE);
    world.http.script.then = &FAILS;
    expect(&world, "set", NEW_QUARK,
           ASK("Which models of Quark do you want to use?" ONLY_A_PART, ",\"choices\":[{\"value\":\"a\",\"label\":\"a\"}]"));
    CHECK(world.http.opened == 2);
    world_close(&world);
}

/** The key is for the address its user typed, whatever another window put under the same name meanwhile. */
static void a_key_goes_only_to_the_address_it_was_given_for(void) {
    static const input OTHER = {"q", "https://window-a.example/v1", WORLD_KEY, "yes", 0};
    static const char REFUSED[] = "failed: q stands for another address by now, so the key was sent nowhere: another window may be "
                                  "adding one of that name, so try again in a moment";
    connector_world world;
    open_asking(&world, QUARK);
    size_t kept = secrets_kept(&world);
    expect(&world, "set", OTHER, REFUSED);
    world_set(&world, PROVIDER("q", "https://quark.example/v1/", "openai", ", \"models\": [\"a\"]"));
    input chosen = OTHER;
    chosen.has_models = 1;
    expect(&world, "set", chosen, REFUSED);
    CHECK(world.http.opened == 0 && secrets_kept(&world) == kept);
    world_close(&world);
}

static void a_key_kept_from_before_is_replaced_and_said_to_be(void) {
    connector_world world;
    open_with(&world, PROVIDER("q", "https://quark.example/v1/", "openai", ", \"service\": \"quark\", \"models\": [\"a\"]"));
    const input before = {"q", NULL, "first-key-123456", NULL, 0};
    expect(&world, "set", before, "{\"provider\":\"q\",\"hasKey\":true}");
    input again = NEW_QUARK;
    again.has_models = 1;
    expect(&world, "set", again,
           "{\"provider\":\"q\",\"hasKey\":true,\"said\":\"It replaces the key that was kept from before.\"}");
    world_close(&world);
}

/** The new key becomes the first account's, so a key only another account has is not replaced, and one more is asked about. */
static void a_key_only_a_further_account_has_is_not_replaced(void) {
    connector_world world;
    open_with(&world, PROVIDER("q", "https://quark.example/v1/", "openai", ", \"service\": \"quark\", \"models\": [\"a\"]"));
    const input first = {"q", NULL, "first-key-123456", NULL, 0};
    const input second = {"q", NULL, "second-key-123456", "yes", 0};
    expect(&world, "set", first, "{\"provider\":\"q\",\"hasKey\":true}");
    expect(&world, "add", second, "{\"account\":\"2\",\"provider\":\"q\",\"hasKey\":true}");
    world_secret_named(&world, "provider.q.key.1")->name[0] = '\0';
    input again = NEW_QUARK;
    again.has_models = 1;
    expect(&world, "set", again, "{\"ask\":{\"input\":\"agree\",\"say\":\"One each. Add another one all the same?\"}}");
    again.agree = "yes";
    expect(&world, "set", again, "{\"provider\":\"q\",\"hasKey\":true}");
    world_close(&world);
}

static void expect_listed(connector_world *world, const char *words) {
    const input nothing = {NULL, NULL, NULL, NULL, 0};
    char *said = said_by(world, "list", nothing);
    if (strstr(said, words) == NULL) {
        check_fail(words, "answered %s", said);
    }
    cJSON_free(said);
}

static void a_connector_without_a_key_is_not_said_to_have_one(void) {
    connector_world world;
    open_with(&world, LOCAL(", \"models\": [\"a\"]"));
    const input local = {"l", "https://local.example/v1", NULL, NULL, 1};
    expect(&world, "set", local, "{\"provider\":\"l\",\"hasKey\":true}");
    expect_listed(&world, "\"said\":\"no key\",\"credential\":\"none\"");
    world_set(&world, PROVIDER("f", "https://nas.example/v1", "openai", ", \"models\": [\"a\"]"));
    const input own = {"f", "https://nas.example/v1", NULL, NULL, 1};
    expect(&world, "set", own, "{\"provider\":\"f\",\"hasKey\":true}");
    expect_listed(&world, "\"said\":\"no key; if it was forgotten, set one\"");
    world_close(&world);
}

/** What a service calls a model is its own word, so nothing in it may act on whoever draws it. */
static void a_model_s_name_is_plain_text(void) {
    static const char *const BODY[] = {
        "{\"data\": [{\"id\": \"new\", \"kinds\": \"chat\", \"title\": \"A\\u001b[2J\\u009b1mB\\r\\n\\u202eC\\u2066 \\u200fD\\u0007 \\u00e9\"}]}"};
    connector_world world;
    open_asking(&world, QUARK);
    answer_with_body(&world, 200, BODY);
    expect(&world, "set", NEW_QUARK,
           ASK("Which models of Quark do you want to use?",
               ",\"choices\":[{\"value\":\"new\",\"label\":\"new\",\"said\":\"A[2J1mBC D \xC3\xA9\"}]"));
    world_close(&world);
}

static void a_key_nobody_checked_is_said_to_be_unchecked(void) {
    connector_world world;
    open_with(&world, PROVIDER("s", "https://silent.example/v1", "openai", ", \"service\": \"silent\", \"models\": [\"a\"]"));
    input known = NEW_SILENT;
    known.has_models = 1;
    expect(&world, "set", known,
           "{\"provider\":\"s\",\"hasKey\":true,\"said\":\"The key is not checked yet: the first prompt will show whether it is right.\"}");
    world_set(&world, PROVIDER("q", "https://quark.example/v1/", "openai", ", \"service\": \"quark\", \"models\": [\"a\"]"));
    known = NEW_QUARK;
    known.has_models = 1;
    expect(&world, "set", known, "{\"provider\":\"q\",\"hasKey\":true}");
    world_close(&world);
}

/** The terms are the service's, whatever its user calls it and however it was added. */
static void the_same_service_under_another_name_is_asked_about_too(void) {
    static const char SECOND[] = "{\"providers\": [{\"id\": \"mine\", \"baseUrl\": \"https://QUARK.example:443/other\", \"format\": \"openai\", "
                                 "\"models\": [\"a\"]}], \"asked\": [{\"id\": \"q\", \"baseUrl\": \"https://quark.example/v1/\", "
                                 "\"format\": \"openai\", \"service\": \"quark\"}]}";
    static const char AGREE[] = "{\"ask\":{\"input\":\"agree\",\"say\":\"One each. Add another one all the same?\"}}";
    connector_world world;
    open_with(&world, SECOND);
    answer_with_body(&world, 500, NULL);
    char *said = said_by(&world, "set", NEW_QUARK);
    CHECK(strstr(said, "\"input\":\"models\"") != NULL);
    cJSON_free(said);
    const input first = {"mine", NULL, "first-key-123456", NULL, 0};
    expect(&world, "set", first, "{\"provider\":\"mine\",\"hasKey\":true}");
    int opened = world.http.opened;
    expect(&world, "set", NEW_QUARK, AGREE);
    CHECK(world.http.opened == opened);
    input agreed = NEW_QUARK;
    agreed.agree = "yes";
    said = said_by(&world, "set", agreed);
    CHECK(strstr(said, "\"input\":\"models\"") != NULL);
    cJSON_free(said);
    const input another = {"mine", NULL, "second-key-123456", NULL, 0};
    expect(&world, "add", another, AGREE);
    world_close(&world);
}

static void an_own_address_needs_no_key_whatever_its_scheme(void) {
    connector_world world;
    open_with(&world, PROVIDER("f", "https://nas.example/v1", "openai", ", \"models\": [\"a\"]"));
    const input own = {"f", "https://nas.example/v1", NULL, NULL, 1};
    expect(&world, "set", own, "{\"provider\":\"f\",\"hasKey\":true}");
    expect_served(&world, "f/a", OPENAI_WHOLE);
    world_close(&world);
}

static void a_broken_list_of_services_takes_nothing_else_away(void) {
    connector_world world;
    world_services = "{";
    world_open(&world);
    expect_served(&world, "open/small", OPENAI_WHOLE);
    world_close(&world);
}

int main(void) {
    spisor_json_use_library_allocator();
    a_service_is_asked_for_its_models_and_nothing_is_saved();
    a_further_page_is_asked_for_until_one_brings_nothing_new();
    the_known_ones_stand_in_when_the_service_does_not_say();
    a_service_that_lists_none_is_not_asked();
    a_refused_key_is_told_before_anything_is_saved();
    the_key_goes_to_the_provider_s_own_host_alone();
    a_provider_of_no_service_is_asked_the_way_of_its_format();
    nothing_is_sent_for_an_provider_that_cannot_be_used_or_a_missing_key();
    a_service_without_accounts_needs_no_key();
    a_second_account_is_asked_about_where_the_terms_speak_against_it();
    an_entry_s_sizes_count_where_the_user_names_none();
    an_address_that_changed_in_the_list_is_offered_and_not_taken();
    only_a_401_of_the_provider_s_own_address_refuses_the_key();
    a_service_that_is_silent_says_what_to_start();
    a_list_without_an_end_is_cut_and_says_so();
    reading_a_list_ends_with_the_time_for_it();
    a_list_whose_further_page_fails_says_that_it_is_a_part();
    a_key_goes_only_to_the_address_it_was_given_for();
    a_key_kept_from_before_is_replaced_and_said_to_be();
    a_key_only_a_further_account_has_is_not_replaced();
    a_connector_without_a_key_is_not_said_to_have_one();
    a_model_s_name_is_plain_text();
    a_key_nobody_checked_is_said_to_be_unchecked();
    the_same_service_under_another_name_is_asked_about_too();
    an_own_address_needs_no_key_whatever_its_scheme();
    a_broken_list_of_services_takes_nothing_else_away();
    return check_summary("models_test");
}
