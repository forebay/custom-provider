/**
 * @file
 * A provider with several accounts: which one a request goes to, what the caller learns to go on with another, and what the
 * user does to them and is told of them.
 */

#include "answers.h"

#include "plugin_keys.h"
#include "spisor/file.h"
#include "pause.h"
#include "threads.h"

#define KEY_ONE WORLD_KEY
#define KEY_TWO "second-key-abcdef"
#define KEY_THREE "third-key-ghijkl"
#define NAMES_THE_KEY "{\"error\":{\"code\":\"invalid_api_key\"}}"

/** The texts an action is given, each NULL to leave it out. */
typedef struct given {
    const char *provider;
    const char *account;
    const char *name;
    const char *key;
} given;

static weivel_c_status act(connector_world *world, const char *method, given texts, weivel_c_operation_answer *answer) {
    const struct {
        const char *name;
        const char *text;
    } inputs[] = {{"provider", texts.provider}, {"account", texts.account}, {"name", texts.name}, {"key", texts.key}};
    weivel_standard_entry entries[4];
    weivel_standard_value arguments;
    weivel_c_operation_answer empty = WEIVEL_INIT(weivel_c_operation_answer);
    plugin_keys keys;
    memset(entries, 0, sizeof entries);
    memset(&arguments, 0, sizeof arguments);
    arguments.kind = WEIVEL_STANDARD_VALUE_RECORD;
    arguments.entries = entries;
    for (size_t index = 0; index < sizeof inputs / sizeof inputs[0]; index++) {
        if (inputs[index].text != NULL) {
            weivel_standard_entry *entry = &entries[arguments.count++];
            entry->key = inputs[index].name;
            entry->key_length = strlen(inputs[index].name);
            entry->value.kind = WEIVEL_STANDARD_VALUE_TEXT;
            entry->value.text = inputs[index].text;
            entry->value.length = strlen(inputs[index].text);
        }
    }
    *answer = empty;
    plugin_keys_describe(&keys, world->connector);
    for (size_t index = 0; index < PLUGIN_KEYS_COUNT; index++) {
        if (strcmp(keys.operations[index].name, method) == 0) {
            return keys.operations[index].call(keys.operations[index].data, &arguments, answer);
        }
    }
    return WEIVEL_C_STATUS_NONE;
}

/** The action's answer as text, `failed: ` and the reason for one that failed; freed with cJSON_free. */
static char *done(connector_world *world, const char *method, given texts) {
    weivel_c_operation_answer answer;
    cJSON *result = NULL;
    weivel_c_status status = act(world, method, texts, &answer);
    if (status == WEIVEL_C_STATUS_OK) {
        CHECK(spisor_json_of_value((const spisor_value *)&answer.result, &result) == SPISOR_OK);
    } else {
        char told[1024];
        snprintf(told, sizeof told, "failed: %s", answer.reason == NULL ? "(no reason)" : answer.reason);
        result = cJSON_CreateString(told);
    }
    char *text = cJSON_PrintUnformatted(result);
    cJSON_Delete(result);
    if (answer.release != NULL) {
        answer.release(answer.release_data, &answer);
    }
    CHECK(strstr(text, "-key-") == NULL);
    return text;
}

static void expect_done(connector_world *world, const char *method, given texts, const char *part) {
    char *text = done(world, method, texts);
    if (strstr(text, part) == NULL) {
        check_fail(part, "%s answered %s", method, text);
    }
    cJSON_free(text);
}

static void add_account(connector_world *world, const char *name, const char *key) {
    const given texts = {"open", NULL, name, key};
    expect_done(world, "add", texts, "\"hasKey\":true");
}

/** A world whose provider `open` has the accounts 1 without a name, 2 (work) and 3 (spare). */
static void open_with_three(connector_world *world) {
    world_open(world);
    add_account(world, "work", KEY_TWO);
    add_account(world, "spare", KEY_THREE);
}

/** Serves `model` on `account`, NULL for the connector's own pick, the vendor answering `status` and `body`. */
static void ask_model_on(connector_world *world, const char *model, const char *account, int64_t status, const char *body,
                         const char *retry_after, forebay_connector_handle_answer *answer) {
    static const char *chunks[1];
    forebay_connector_handle_argument argument = SPISOR_INIT(forebay_connector_handle_argument);
    forebay_connector_handle_answer empty = SPISOR_INIT(forebay_connector_handle_answer);
    asked_request asked;
    ask_for(&asked, model, 0);
    argument.request = &asked.request;
    argument.token = 1;
    argument.account = account;
    chunks[0] = body;
    world_script(world, status, chunks, 1);
    if (retry_after != NULL) {
        world->http.script.header_names[0] = "retry-after";
        world->http.script.header_values[0] = retry_after;
    }
    *answer = empty;
    CHECK(world->definition->handle(world->definition->context, &argument, answer, NULL) == SPISOR_OK);
}

static void ask_on(connector_world *world, const char *account, int64_t status, const char *body, const char *retry_after,
                   forebay_connector_handle_answer *answer) {
    ask_model_on(world, "open/small", account, status, body, retry_after, answer);
}

static int is_text(const char *text, const char *expected) {
    return expected == NULL ? text == NULL : text != NULL && strcmp(text, expected) == 0;
}

/** Expects the answer to name `account` and, unless `key` is NULL, the vendor to have been asked with that key. */
static void expect_asked(const connector_world *world, const forebay_connector_handle_answer *answer, const char *account,
                         const char *key, const char *label) {
    if (!is_text(answer->account, account)) {
        check_fail(label, "expected account %s, got %s", account == NULL ? "(none)" : account,
                   answer->account == NULL ? "(none)" : answer->account);
    }
    if (key != NULL && strstr(world->http.secret_line, key) == NULL) {
        check_fail(label, "was asked with another account's key");
    }
}

/** Expects the connector's own pick to be `account`, which answers. */
static void expect_model_pick(connector_world *world, const char *model, const char *account, const char *key, const char *label) {
    forebay_connector_handle_answer answer;
    ask_model_on(world, model, NULL, 200, OPENAI_WHOLE, NULL, &answer);
    CHECK(answer.kind == FOREBAY_CONNECTOR_HANDLE_RESPONSE);
    expect_asked(world, &answer, account, key, label);
    world_release(world, &answer);
}

static void expect_pick(connector_world *world, const char *account, const char *key, const char *label) {
    expect_model_pick(world, "open/small", account, key, label);
}

/** Has the vendor answer `status` on the account, expecting the connector to answer `answered` for it. */
static void fail_with(connector_world *world, const char *account, int64_t status, const char *body, const char *retry_after,
                      int64_t answered) {
    forebay_connector_handle_answer answer;
    ask_on(world, account, status, body, retry_after, &answer);
    CHECK(answer.failure != NULL && answer.failure->status == (uint32_t)answered);
    expect_asked(world, &answer, account == NULL ? "1" : account, NULL, "a failure names its account");
    world_release(world, &answer);
}

static void fail_on(connector_world *world, const char *account, int64_t status, const char *body, const char *retry_after) {
    fail_with(world, account, status, body, retry_after, status);
}

/** Expects the accounts of `model` as `id:+` for one that is free, `id:<milliseconds>` for a limit and `id:-` else. */
static void expect_accounts(connector_world *world, const char *model, const char *expected) {
    forebay_connector_accounts_argument argument = SPISOR_INIT(forebay_connector_accounts_argument);
    forebay_connector_accounts_answer answer = SPISOR_INIT(forebay_connector_accounts_answer);
    char told[256] = "";
    argument.model = model;
    CHECK(world->definition->accounts(world->definition->context, &argument, &answer, NULL) == SPISOR_OK);
    for (size_t index = 0; index < answer.count; index++) {
        const forebay_provider_account *account = &answer.accounts[index];
        char stands[64];
        snprintf(stands, sizeof stands, "%.0f", account->available_at - world_clock);
        snprintf(told + strlen(told), sizeof told - strlen(told), "%s%s:%s", index == 0 ? "" : " ", account->id,
                 account->available ? "+" : account->knows_available_at ? stands : "-");
    }
    world->definition->release_accounts_answer(world->definition->context, &answer);
    CHECK(answer.accounts == NULL && answer.count == 0 && answer.storage == NULL);
    if (strcmp(told, expected) != 0) {
        check_fail(expected, "the accounts are %s", told);
    }
}

static void the_first_free_one_answers_and_the_first_comes_back(void) {
    connector_world world;
    double began = world_clock;
    open_with_three(&world);
    expect_pick(&world, "1", KEY_ONE, "all are free");
    fail_on(&world, NULL, 429, "{}", "60");
    expect_accounts(&world, "open/small", "1:60000 2:+ 3:+");
    expect_pick(&world, "2", KEY_TWO, "the first is limited");
    fail_on(&world, "2", 429, "{}", "30");
    expect_accounts(&world, "open/small", "1:60000 2:30000 3:+");
    expect_pick(&world, "3", KEY_THREE, "two are limited");
    world_clock += 30000;
    expect_pick(&world, "2", KEY_TWO, "the second is free again");
    world_clock += 30000;
    expect_pick(&world, "1", KEY_ONE, "the first is free again");
    CHECK(strstr(world.log, "work") == NULL);
    world_clock = began;
    world_close(&world);
}

/** Every window and subagent asks in just that moment, and each that moves on has another account read its conversation anew. */
static void one_that_is_free_again_in_a_moment_is_waited_for_by_every_request(void) {
    connector_world world;
    forebay_connector_handle_answer answer;
    double began = world_clock;
    open_with_three(&world);
    fail_on(&world, NULL, 429, "{}", "3600");
    fail_on(&world, "2", 429, "{}", "8");
    expect_pick(&world, "3", KEY_THREE, "eight seconds are no moment");
    world_clock += 3000;
    int opened = world.http.opened;
    ask_on(&world, NULL, 200, OPENAI_WHOLE, NULL, &answer);
    expect_own_failure(&answer, 429, "FOREBAY_REPLY_RATE_LIMITED", "is cooling down");
    expect_wait(&answer, 5000);
    expect_asked(&world, &answer, "2", NULL, "the one to wait for");
    CHECK(world.http.opened == opened);
    world_release(&world, &answer);
    ask_on(&world, "3", 200, OPENAI_WHOLE, NULL, &answer);
    expect_asked(&world, &answer, "3", KEY_THREE, "one the caller names is asked at once");
    world_release(&world, &answer);
    world_clock += 5000;
    expect_pick(&world, "2", KEY_TWO, "the wait is over");
    world_clock = began;
    world_close(&world);
}

static void with_all_limited_nothing_is_sent_and_the_first_end_is_told(void) {
    connector_world world;
    forebay_connector_handle_answer answer;
    open_with_three(&world);
    fail_on(&world, "1", 429, "{}", "60");
    fail_on(&world, "2", 429, "{}", "30");
    fail_on(&world, "3", 401, "{}", NULL);
    int opened = world.http.opened;
    ask_on(&world, NULL, 200, OPENAI_WHOLE, NULL, &answer);
    expect_own_failure(&answer, 429, "FOREBAY_REPLY_RATE_LIMITED", "is cooling down");
    expect_wait(&answer, 30000);
    expect_asked(&world, &answer, NULL, NULL, "no account was asked");
    CHECK(world.http.opened == opened);
    world_release(&world, &answer);
    world_close(&world);
}

/** Another window may have met its limit since it was listed, and the caller goes on itself. */
static void a_named_account_is_asked_alone(void) {
    connector_world world;
    forebay_connector_handle_answer answer;
    open_with_three(&world);
    fail_on(&world, "2", 429, "{}", "30");
    int opened = world.http.opened;
    ask_on(&world, "2", 200, OPENAI_WHOLE, NULL, &answer);
    expect_own_failure(&answer, 429, "FOREBAY_REPLY_RATE_LIMITED", "is cooling down");
    world_release(&world, &answer);
    ask_on(&world, "9", 200, OPENAI_WHOLE, NULL, &answer);
    expect_own_failure(&answer, 401, "FOREBAY_REPLY_API_ERROR", "no usable API key");
    CHECK(world.http.opened == opened);
    world_release(&world, &answer);
    ask_on(&world, "3", 200, OPENAI_WHOLE, NULL, &answer);
    expect_asked(&world, &answer, "3", KEY_THREE, "a named account");
    world_release(&world, &answer);
    world_close(&world);
}

/** With another account to ask, a refused key is not asked again by every request. */
static void a_refused_account_rests_while_another_answers(void) {
    static const struct {
        int64_t status;
        const char *body;
        int64_t answered;
        const char *said;
    } REFUSALS[] = {{400, NAMES_THE_KEY, 401, "had its key refused with 400"},
                    {401, "{}", 401, "had its key refused with 401"},
                    {403, NAMES_THE_KEY, 401, "had its key refused with 403"}};
    for (size_t index = 0; index < sizeof REFUSALS / sizeof REFUSALS[0]; index++) {
        connector_world world;
        double began = world_clock;
        open_with_three(&world);
        fail_with(&world, NULL, REFUSALS[index].status, REFUSALS[index].body, NULL, REFUSALS[index].answered);
        const given listed = {NULL, NULL, NULL, NULL};
        expect_done(&world, "list", listed, REFUSALS[index].said);
        expect_accounts(&world, "open/small", "1:- 2:+ 3:+");
        world_clock += 44000;
        expect_pick(&world, "2", KEY_TWO, "the first was refused");
        world_clock += 2000;
        expect_pick(&world, "1", KEY_ONE, "the refusal is over");
        world_clock = began;
        world_close(&world);
    }
}

/** Nothing but a payment ends it, so it is not asked again and again; the user who paid says so with one action. */
static void an_account_without_credit_rests_ten_minutes_or_until_the_user_says_so(void) {
    static const char *const BODIES[] = {"{\"error\":{\"code\":\"insufficient_quota\",\"type\":\"insufficient_quota\"}}", "{}"};
    static const int64_t STATUSES[] = {429, 402};
    const given open = {"open", NULL, NULL, NULL};
    const given listed = {NULL, NULL, NULL, NULL};
    for (size_t index = 0; index < 2; index++) {
        connector_world world;
        double began = world_clock;
        open_with_three(&world);
        fail_with(&world, NULL, STATUSES[index], BODIES[index], NULL, 402);
        expect_accounts(&world, "open/small", "1:- 2:+ 3:+");
        expect_done(&world, "list", listed, "Account 1 has no credit left");
        world_clock += 599000;
        expect_pick(&world, "2", KEY_TWO, "the first has no credit");
        expect_done(&world, "tryAgain", open, "\"provider\":\"open\"");
        expect_pick(&world, "1", KEY_ONE, "the user says that it has");
        fail_with(&world, NULL, STATUSES[index], BODIES[index], NULL, 402);
        world_clock += 601000;
        expect_pick(&world, "1", KEY_ONE, "ten minutes are over");
        world_clock = began;
        world_close(&world);
    }
}

#define HOW "The first free one answers, so a limited one is asked again as soon as its limit ends."

static void expect_row(connector_world *world, const char *row) {
    const given listed = {NULL, NULL, NULL, NULL};
    expect_done(world, "list", listed, row);
}

/** Has the account's request, sent before its limit of 60 seconds was heard, come back with a limit of a second. */
static void limit_for_a_minute(void *data) {
    fail_on(data, "2", 429, "{}", "60");
}

static void limit_meanwhile(connector_world *world, const char *account) {
    forebay_connector_handle_answer answer;
    static const char *chunks[] = {"{}"};
    CHECK(strcmp(account, "2") == 0);
    world_script(world, 429, chunks, 1);
    world->http.script.header_names[0] = "retry-after";
    world->http.script.header_values[0] = "1";
    world->http.script.meanwhile = limit_for_a_minute;
    world->http.script.meanwhile_data = world;
    CHECK(world_handle(world, "open/small", 0, 1, &answer) == SPISOR_OK);
    expect_asked(world, &answer, "2", NULL, "the slower request");
    world_release(world, &answer);
}

#define ONLY_THE_MODEL "{\"error\":{\"message\":\"your API key may not use this model\"}}"

/** Some servers name a limit per minute like missing credit, and say how long it lasts. */
static void a_wait_the_vendor_names_is_a_limit_whatever_its_code_says(void) {
    connector_world world;
    open_with_three(&world);
    fail_on(&world, NULL, 429, "{\"error\":{\"code\":\"insufficient_quota\"}}", "20");
    expect_accounts(&world, "open/small", "1:20000 2:+ 3:+");
    fail_with(&world, "2", 402, "{}", "20", 402);
    expect_accounts(&world, "open/small", "1:20000 2:- 3:+");
    world_close(&world);
}

/**
 * It may be the model, the region or the text, so the key is not called refused and serves other models as before; but the
 * account that may not use a model is not asked for it first by every request, each of which would be sent twice.
 */
static void an_account_a_vendor_refuses_a_model_is_asked_last_for_that_model(void) {
    connector_world world;
    double began = world_clock;
    open_with_three(&world);
    fail_on(&world, NULL, 403, ONLY_THE_MODEL, NULL);
    expect_accounts(&world, "open/small", "2:+ 3:+ 1:+");
    expect_accounts(&world, "open/large", "1:+ 2:+ 3:+");
    expect_pick(&world, "2", KEY_TWO, "the first may not use the model");
    expect_model_pick(&world, "open/large", "1", KEY_ONE, "but another one");
    expect_row(&world, "Account 1 answers next. The vendor refused its request for small, so the others are asked for that first.");
    fail_on(&world, "2", 429, "{}", "60");
    fail_on(&world, "3", 429, "{}", "60");
    expect_pick(&world, "1", KEY_ONE, "nobody else is free");
    world_clock += 599000;
    expect_accounts(&world, "open/small", "2:+ 3:+ 1:+");
    world_clock += 2000;
    expect_accounts(&world, "open/small", "1:+ 2:+ 3:+");
    world_clock = began;
    world_close(&world);
}

/** Vendors count by model, free plans above all, so the rest of the account goes on serving. */
static void a_limit_rests_the_account_for_the_model_that_was_asked(void) {
    connector_world world;
    double began = world_clock;
    open_with_three(&world);
    fail_on(&world, NULL, 429, "{}", "3600");
    expect_accounts(&world, "open/small", "1:3600000 2:+ 3:+");
    expect_accounts(&world, "open/large", "1:+ 2:+ 3:+");
    expect_model_pick(&world, "open/large", "1", KEY_ONE, "the other model");
    expect_pick(&world, "2", KEY_TWO, "the limited one");
    expect_row(&world, "\"state\":\"ready\",\"said\":\"Account 1 is limited for 1 h 0 min. Account 2 (work) answers next.");
    world_set(&world, "{\"providers\": [{\"id\": \"open\", \"baseUrl\": \"https://open.example/v1\", \"format\": \"openai\", "
                      "\"models\": [\"small\", \"large\"]}]}");
    expect_row(&world, "\"state\":\"ready\",\"said\":\"Account 1 answers next. It is limited for small for 1 h 0 min. Account 2 (work) "
                       "is ready. Account 3 (spare) is ready. Account 2 (work) was asked last. " HOW "\"");
    fail_on(&world, "2", 429, "{\"error\":{\"details\":{\"error_code\":\"enforced_spend_limit_reached\"}}}", "60");
    expect_accounts(&world, "open/large", "1:+ 2:60000 3:+");
    world_clock = began;
    world_close(&world);
}

/** What another window heard later of the same limit must not send the next request into it. */
static void a_shorter_limit_does_not_shorten_the_one_that_runs(void) {
    connector_world world;
    open_with_three(&world);
    fail_on(&world, NULL, 429, "{}", "60");
    limit_meanwhile(&world, "2");
    expect_accounts(&world, "open/small", "1:60000 2:60000 3:+");
    world_close(&world);
}

/** One model's limit is measured on the clock the account was last seen on, also when another model was asked since. */
static void a_clock_set_back_keeps_what_was_left_of_each_model_s_limit(void) {
    connector_world world;
    double began = world_clock;
    open_with_three(&world);
    fail_on(&world, NULL, 429, "{}", "60");
    world_clock += 20000;
    expect_model_pick(&world, "open/large", "1", KEY_ONE, "seen at 20 seconds");
    world_clock -= 3600000;
    expect_accounts(&world, "open/small", "1:40000 2:+ 3:+");
    expect_model_pick(&world, "open/large", "1", KEY_ONE, "the clock went back");
    expect_accounts(&world, "open/small", "1:40000 2:+ 3:+");
    world_clock += 40000;
    expect_pick(&world, "1", KEY_ONE, "the limit is over");
    world_clock = began;
    world_close(&world);
}

static void ask_on_the_first_meanwhile(void *data) {
    fail_on(data, NULL, 429, "{}", "60");
}

/** Both were sent before either limit came back, and both find the same next account. */
static void two_windows_that_meet_one_limit_go_on_alike(void) {
    connector_world world;
    forebay_connector_handle_answer answer;
    static const char *chunks[] = {"{}"};
    open_with_three(&world);
    world_script(&world, 429, chunks, 1);
    world.http.script.meanwhile = ask_on_the_first_meanwhile;
    world.http.script.meanwhile_data = &world;
    CHECK(world_handle(&world, "open/small", 0, 2, &answer) == SPISOR_OK);
    expect_asked(&world, &answer, "1", NULL, "the slower window");
    world_release(&world, &answer);
    expect_accounts(&world, "open/small", "1:60000 2:+ 3:+");
    world_close(&world);
}

static void lists_no_account_that_cannot_be_asked(void) {
    connector_world world;
    const given paused = {"open", NULL, NULL, NULL};
    open_with_three(&world);
    CHECK(world_remove_secret(&world, "provider.open.key.2", NULL) == WEIVEL_STATUS_OK);
    expect_accounts(&world, "open/small", "1:+ 3:+");
    expect_accounts(&world, "gone/small", "");
    expect_accounts(&world, "broken/small", "");
    expect_accounts(&world, "no-slash", "");
    expect_done(&world, "pause", paused, "\"provider\":\"open\"");
    expect_accounts(&world, "open/small", "");
    world_close(&world);
}

static void refuses_a_call_for_the_accounts_it_cannot_read(void) {
    connector_world world;
    world_open(&world);
    const forebay_connector_definition *definition = world.definition;
    forebay_connector_accounts_argument argument = SPISOR_INIT(forebay_connector_accounts_argument);
    forebay_connector_accounts_answer answer = SPISOR_INIT(forebay_connector_accounts_answer);
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    CHECK(definition->accounts(definition->context, NULL, &answer, NULL) == SPISOR_MALFORMED);
    CHECK(definition->accounts(definition->context, &argument, &answer, NULL) == SPISOR_MALFORMED);
    argument.model = "open/small";
    CHECK(definition->accounts(definition->context, &argument, NULL, NULL) == SPISOR_MALFORMED);
    world.refuse_secrets = "the secrets file is locked";
    CHECK(definition->accounts(definition->context, &argument, &answer, &refusal) == SPISOR_REFUSED);
    CHECK(refusal.detail != NULL && strstr(refusal.detail, "locked") != NULL);
    definition->release_refusal(definition->context, &refusal);
    world.refuse_secrets = NULL;
    custom_connector_end(world.connector);
    CHECK(definition->accounts(definition->context, &argument, &answer, NULL) == SPISOR_REFUSED);
    world_close(&world);
}

/** The secret is named by numbers alone, since a name may be the user's address. */
static void an_account_is_added_behind_the_others(void) {
    connector_world world;
    const given nameless = {"open", NULL, NULL, KEY_THREE};
    world_open(&world);
    add_account(&world, "me@home.example", KEY_TWO);
    CHECK(strcmp(world_secret_named(&world, "provider.open.key.2")->value, "https://open.example " KEY_TWO) == 0);
    expect_done(&world, "add", nameless, "\"account\":\"3\"");
    expect_accounts(&world, "open/small", "1:+ 2:+ 3:+");
    CHECK(strstr(world.log, "home") == NULL);
    world_close(&world);
}

static void the_first_account_added_to_an_provider_without_a_key_is_its_first(void) {
    connector_world world;
    const given added = {"open", NULL, "work", KEY_TWO};
    world_open(&world);
    CHECK(world_remove_secret(&world, "provider.open.key.1", NULL) == WEIVEL_STATUS_OK);
    expect_done(&world, "add", added, "\"account\":\"1\"");
    expect_accounts(&world, "open/small", "1:+");
    world_close(&world);
}

static void an_account_that_cannot_be_used_is_refused_and_not_kept(void) {
    connector_world world;
    open_with_three(&world);
    static const struct {
        given texts;
        const char *why;
    } REFUSED[] = {
        {{"open", NULL, "again", KEY_ONE}, "this is the key account 1 already has"},
        {{"open", NULL, NULL, KEY_TWO}, "this is the key account 2 (work) already has"},
        {{"open", NULL, "Work", "fourth"}, "another account of this provider has that name"},
        {{"open", NULL, "7", "fourth"}, "is a number"},
        {{"open", NULL, "a\nb", "fourth"}, "holds a line break"},
        {{"open", NULL, "a name of more than sixty-four bytes, which no row of a terminal shows", "fourth"}, "too long"},
        {{"open", NULL, "new", "with space"}, "other than visible ASCII"},
        {{"ghost", NULL, "new", "fourth"}, "holds no provider called ghost"},
        {{"open", NULL, "new", NULL}, "add-account needs a provider and a key"},
        {{NULL, NULL, "new", "fourth"}, "add-account needs a provider and a key"},
    };
    for (size_t index = 0; index < sizeof REFUSED / sizeof REFUSED[0]; index++) {
        expect_done(&world, "add", REFUSED[index].texts, REFUSED[index].why);
    }
    expect_accounts(&world, "open/small", "1:+ 2:+ 3:+");
    CHECK(world_secret_named(&world, "provider.open.key.4") == NULL);
    world_close(&world);
}

/** What a user types into the field beside the key's is not told to whoever reads the screen or the log. */
static void a_key_typed_into_another_field_is_not_repeated(void) {
    connector_world world;
    static const char KEY_IN_PLACE[] = "sk-proj-4f9a8b7c6d5e4f3a2b1c";
    const given as_name = {"open", NULL, KEY_IN_PLACE, "fourth"};
    const given as_account = {"open", KEY_IN_PLACE, NULL, NULL};
    static const char *const METHODS[] = {"add", "removeOne", "putFirst"};
    open_with_three(&world);
    for (size_t index = 0; index < 3; index++) {
        char *text = done(&world, METHODS[index], index == 0 ? as_name : as_account);
        CHECK(strstr(text, "looks like a key") != NULL && strstr(text, "4f9a") == NULL);
        cJSON_free(text);
    }
    expect_accounts(&world, "open/small", "1:+ 2:+ 3:+");
    static const char *const REFUSED[] = {"sk-short", "gsk_abcdef", "AIzaSyabc", "4f9a8b7c6d5e4f3a2b1c", "fourth"};
    for (size_t index = 0; index < sizeof REFUSED / sizeof REFUSED[0]; index++) {
        const given named = {"open", NULL, REFUSED[index], "fourth"};
        expect_done(&world, "add", named, "looks like a key");
    }
    add_account(&world, "customer-project-2025", "fourth");
    add_account(&world, "openai_team_berlin_2", "fifth");
    add_account(&world, "skiing", "sixth");
    world_close(&world);
}

/** Another window's add, begun at the first use of the secrets of the one that is measured. */
typedef struct second_adder {
    connector_world *world;
    given texts;
    test_thread thread;
    int is_started;
    char *answer;
} second_adder;

static void add_second(void *data) {
    second_adder *second = data;
    second->answer = done(second->world, "add", second->texts);
}

static void start_second(void *data) {
    second_adder *second = data;
    if (second->is_started) {
        return;
    }
    second->is_started = 1;
    CHECK(start_test_thread(&second->thread, add_second, second));
    for (int waited = 0; waited < 50; waited++) {
        pause_briefly();
    }
}

/** Adds `first` while another adds `second`, which is answered with `told`; the accounts then are `expected`. */
static void expect_two_adds(int has_key, given first, given second, const char *told, const char *expected) {
    connector_world world;
    second_adder adder;
    world_open(&world);
    if (!has_key) {
        CHECK(world_remove_secret(&world, "provider.open.key.1", NULL) == WEIVEL_STATUS_OK);
    }
    memset(&adder, 0, sizeof adder);
    adder.world = &world;
    adder.texts = second;
    world.during_secrets = start_second;
    world.during_secrets_data = &adder;
    char *answer = done(&world, "add", first);
    CHECK(strstr(answer, "\"hasKey\":true") != NULL);
    cJSON_free(answer);
    join_test_thread(&adder.thread);
    if (strstr(adder.answer, told) == NULL) {
        check_fail(told, "the second add answered %s", adder.answer);
    }
    cJSON_free(adder.answer);
    expect_accounts(&world, "open/small", expected);
    world_close(&world);
}

static void two_that_add_at_once_are_told_what_is_there_by_then(void) {
    const given two = {"open", NULL, "work", KEY_TWO};
    const given three = {"open", NULL, "spare", KEY_THREE};
    const given same_key = {"open", NULL, "spare", KEY_TWO};
    const given same_name = {"open", NULL, "work", KEY_THREE};
    expect_two_adds(0, two, three, "\"account\":\"2\"", "1:+ 2:+");
    expect_two_adds(1, two, three, "\"account\":\"3\"", "1:+ 2:+ 3:+");
    expect_two_adds(1, two, same_key, "this is the key account 2 (work) already has", "1:+ 2:+");
    expect_two_adds(1, two, same_name, "another account of this provider has that name", "1:+ 2:+");
}

/** The accounts service with an upsert that fails for the record that would mark the key's second renewal. */
typedef struct failing_store {
    forebay_accounts_definition service;
    const forebay_accounts_definition *real;
    int left;
} failing_store;

static spisor_status upsert_until_it_fails(void *context, const forebay_accounts_upsert_argument *argument,
                                           forebay_accounts_upsert_answer *answer, spisor_refusal *refusal) {
    failing_store *failing = context;
    if (strstr(argument->store, "provider.open.json") != NULL && failing->left-- <= 0) {
        return spisor_refuse(refusal, "the disk is full", NULL);
    }
    return failing->real->upsert(failing->real->context, argument, answer, refusal);
}

/** A key that is in use although its add failed would pay for requests no screen explains. */
static void an_add_that_fails_leaves_no_key(void) {
    for (int written = 0; written < 3; written++) {
        connector_world world;
        failing_store failing;
        const given added = {"open", NULL, "work", KEY_TWO};
        world_open(&world);
        CHECK(world_remove_secret(&world, "provider.open.key.1", NULL) == WEIVEL_STATUS_OK);
        failing.real = world.hooks.accounts.service;
        failing.service = *failing.real;
        failing.service.context = &failing;
        failing.service.upsert = upsert_until_it_fails;
        failing.left = written;
        world.connector->hooks.accounts.service = &failing.service;
        expect_done(&world, "add", added, "failed: the disk is full");
        CHECK(world_secret_named(&world, "provider.open.key.1") == NULL);
        world.connector->hooks.accounts.service = failing.real;
        expect_accounts(&world, "open/small", "");
        world_close(&world);
    }
}

/** The host's secrets cannot be listed, so nothing else would name a key whose account's record is gone. */
static void a_lost_store_hides_no_key(void) {
    connector_world world;
    char store[WORLD_PATH_BYTES + 48];
    const given open = {"open", NULL, NULL, NULL};
    const given second = {"open", "2", NULL, NULL};
    open_with_three(&world);
    snprintf(store, sizeof store, "%s/provider.open.json", world.accounts_folder);
    CHECK(remove(store) == 0);
    expect_accounts(&world, "open/small", "1:+ 2:+ 3:+");
    fail_on(&world, "1", 429, "{}", "60");
    expect_pick(&world, "2", KEY_TWO, "the store is new");
    expect_done(&world, "removeOne", second, "\"hasKey\":true");
    CHECK(world_secret_named(&world, "provider.open.key.2") == NULL);
    expect_accounts(&world, "open/small", "1:60000 3:+");
    CHECK(remove(store) == 0);
    expect_done(&world, "remove", open, "\"hasKey\":false");
    CHECK(world_secret_named(&world, "provider.open.key.1") == NULL);
    CHECK(world_secret_named(&world, "provider.open.key.3") == NULL);
    world_close(&world);
}

/** A row that says ready while every request fails leaves the user nothing to do. */
static void a_damaged_store_is_told_and_mended_when_the_user_acts(void) {
    connector_world world;
    char store[WORLD_PATH_BYTES + 48];
    char kept[WORLD_PATH_BYTES + 64];
    const given open = {"open", NULL, NULL, NULL};
    static const char *const DAMAGED[] = {"{\"accounts\": [{\"id\"", "[]"};
    static const char *const METHODS[] = {"tryAgain", "remove"};
    for (size_t index = 0; index < 2; index++) {
        open_with_three(&world);
        snprintf(store, sizeof store, "%s/provider.open.json", world.accounts_folder);
        snprintf(kept, sizeof kept, "%s.damaged", store);
        world_write(store, DAMAGED[index]);
        expect_row(&world, "\"state\":\"problem\",\"said\":\"the list of its accounts is damaged, so no request is sent to it\",\"fix\":"
                           "\"try again, which keeps every key and forgets the accounts' names, order and limits\"");
        expect_done(&world, METHODS[index], open, "\"provider\":\"open\"");
        expect_accounts(&world, "open/small", index == 0 ? "1:+ 2:+ 3:+" : "");
        CHECK(remove(kept) == 0);
        CHECK((world_secret_named(&world, "provider.open.key.3") == NULL) == (index == 1));
        world_close(&world);
    }
}

/** Another program may hold the file for a moment, and what cannot be read must not be replaced. */
static void a_store_that_cannot_be_read_is_not_called_damaged_and_not_replaced(void) {
    connector_world world;
    char store[WORLD_PATH_BYTES + 48];
    char inside[WORLD_PATH_BYTES + 64];
    const given open = {"open", NULL, NULL, NULL};
    open_with_three(&world);
    snprintf(store, sizeof store, "%s/provider.open.json", world.accounts_folder);
    snprintf(inside, sizeof inside, "%s/held", store);
    CHECK(remove(store) == 0 && spisor_make_directories(store) == SPISOR_OK);
    world_write(inside, "what stands in its place");
    expect_row(&world, "\"state\":\"problem\",\"said\":\"the list of its accounts could not be read now\",\"fix\":\"look again in a moment\"");
    expect_done(&world, "tryAgain", open, "failed: the list of the provider's accounts could not be read now");
    CHECK(remove(inside) == 0);
    world_close(&world);
}

static void trying_again_brings_no_removed_account_back(void) {
    connector_world world;
    const given open = {"open", NULL, NULL, NULL};
    const given first = {"open", "1", NULL, NULL};
    open_with_three(&world);
    expect_done(&world, "removeOne", first, "\"hasKey\":true");
    expect_done(&world, "tryAgain", open, "\"provider\":\"open\"");
    expect_row(&world, "\"said\":\"Account 2 (work) answers next.");
    world_close(&world);
}

/** Another window's action, open for as long as its user takes. */
static void try_again_on_thread(void *data) {
    second_adder *second = data;
    second->answer = done(second->world, "tryAgain", second->texts);
}

static int never_over(const void *data) {
    (void)data;
    return 0;
}

static void an_action_says_what_it_waits_for(void) {
    static const lock_waiter PATIENT = {never_over, NULL};
    connector_world world;
    second_adder waiting;
    double began = world_clock;
    patient_lock *held = NULL;
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    world_open(&world);
    memset(&waiting, 0, sizeof waiting);
    waiting.world = &world;
    waiting.texts.provider = "open";
    CHECK(provider_actions_lock(&world.hooks.accounts, "open", &PATIENT, &held, &refusal) == SPISOR_OK);
    CHECK(start_test_thread(&waiting.thread, try_again_on_thread, &waiting));
    for (int waited = 0; waited < 50; waited++) {
        pause_briefly();
    }
    world_clock += 6000;
    join_test_thread(&waiting.thread);
    patient_lock_release(held);
    if (strstr(waiting.answer, "failed: another action on this provider is still open") == NULL) {
        check_fail("another action is open", "the one that waited answered %s", waiting.answer);
    }
    cJSON_free(waiting.answer);
    world_clock = began;
    world_close(&world);
}

static void a_key_is_set_for_the_account_the_user_names(void) {
    connector_world world;
    const given which = {"open", NULL, NULL, "fresh-one"};
    const given by_name = {"open", "WORK", NULL, "fresh-one"};
    const given taken = {"open", "3", NULL, "fresh-one"};
    const given own = {"open", "2", NULL, "fresh-one"};
    const given unknown = {"open", "home", NULL, "fresh-two"};
    open_with_three(&world);
    fail_on(&world, "2", 429, "{}", "60");
    expect_done(&world, "set", which,
                "{\"ask\":{\"input\":\"account\",\"say\":\"Which account? Type its number: 1, 2 (work), 3 (spare)\"}}");
    expect_accounts(&world, "open/small", "1:+ 2:60000 3:+");
    expect_done(&world, "set", by_name, "\"hasKey\":true");
    CHECK(strcmp(world_secret_named(&world, "provider.open.key.2")->value, "https://open.example fresh-one") == 0);
    expect_accounts(&world, "open/small", "1:+ 2:+ 3:+");
    expect_done(&world, "set", taken, "this is the key account 2 (work) already has");
    expect_done(&world, "set", own, "\"hasKey\":true");
    expect_done(&world, "set", unknown, "has no account home, its accounts are 1, 2 (work), 3 (spare)");
    world_close(&world);
}

static void the_user_says_which_account_is_asked_first(void) {
    connector_world world;
    const given spare = {"open", "spare", NULL, NULL};
    const given work = {"open", "2", NULL, NULL};
    const given which = {"open", NULL, NULL, NULL};
    open_with_three(&world);
    expect_done(&world, "putFirst", which, "\"input\":\"account\"");
    expect_done(&world, "putFirst", spare, "\"provider\":\"open\"");
    expect_accounts(&world, "open/small", "3:+ 1:+ 2:+");
    expect_done(&world, "putFirst", work, "\"provider\":\"open\"");
    expect_accounts(&world, "open/small", "2:+ 3:+ 1:+");
    expect_pick(&world, "2", KEY_TWO, "the one put first");
    fail_on(&world, "2", 429, "{}", "60");
    expect_pick(&world, "3", KEY_THREE, "the one behind it");
    world_close(&world);
}

static void a_removed_account_takes_its_key_with_it(void) {
    connector_world world;
    const given first = {"open", "1", NULL, NULL};
    const given work = {"open", "work", NULL, NULL};
    const given last = {"open", NULL, NULL, NULL};
    open_with_three(&world);
    expect_done(&world, "removeOne", last, "\"input\":\"account\"");
    expect_done(&world, "removeOne", first, "\"hasKey\":true");
    CHECK(world_secret_named(&world, "provider.open.key.1") == NULL);
    expect_accounts(&world, "open/small", "2:+ 3:+");
    expect_pick(&world, "2", KEY_TWO, "the first is gone");
    expect_done(&world, "removeOne", work, "\"hasKey\":true");
    expect_done(&world, "removeOne", last, "\"hasKey\":false");
    CHECK(world_secret_named(&world, "provider.open.key.2") == NULL);
    CHECK(world_secret_named(&world, "provider.open.key.3") == NULL);
    expect_accounts(&world, "open/small", "");
    add_account(&world, "work", KEY_TWO);
    expect_accounts(&world, "open/small", "1:+");
    world_close(&world);
}

/** A removed account's key is still in the vendor's hands when its request comes back. */
static void remove_the_first(void *data) {
    const given first = {"open", "1", NULL, NULL};
    expect_done(data, "removeOne", first, "\"hasKey\":true");
}

static void a_limit_of_an_account_removed_meanwhile_brings_it_not_back(void) {
    connector_world world;
    forebay_connector_handle_answer answer;
    static const char *chunks[] = {"{}"};
    open_with_three(&world);
    world_script(&world, 429, chunks, 1);
    world.http.script.meanwhile = remove_the_first;
    world.http.script.meanwhile_data = &world;
    CHECK(world_handle(&world, "open/small", 0, 1, &answer) == SPISOR_OK);
    world_release(&world, &answer);
    expect_accounts(&world, "open/small", "2:+ 3:+");
    world_close(&world);
}

/** The keys outlive their provider, are listed as one and go together. */
static void the_keys_of_a_removed_provider_are_removed_together(void) {
    connector_world world;
    const given listed = {NULL, NULL, NULL, NULL};
    const given gone = {"open", NULL, NULL, NULL};
    open_with_three(&world);
    world_set(&world, "{\"providers\": []}");
    expect_done(&world, "forget", gone, "\"provider\":\"open\"");
    expect_done(&world, "list", listed, "{\"id\":\"open\",\"label\":\"open\",\"state\":\"unused\"");
    expect_done(&world, "remove", gone, "\"hasKey\":false");
    CHECK(world_secret_named(&world, "provider.open.key.1") == NULL);
    CHECK(world_secret_named(&world, "provider.open.key.2") == NULL);
    CHECK(world_secret_named(&world, "provider.open.key.3") == NULL);
    expect_done(&world, "list", listed, "\"items\":[]");
    world_close(&world);
}

static void the_provider_says_how_each_account_stands_and_which_is_next(void) {
    connector_world world;
    double began = world_clock;
    open_with_three(&world);
    expect_row(&world, "\"state\":\"ready\",\"said\":\"Account 1 answers next. Account 2 (work) is ready. Account 3 (spare) is "
                       "ready. " HOW "\"");
    fail_on(&world, "1", 429, "{}", "7500");
    fail_on(&world, "2", 401, "{}", NULL);
    expect_row(&world, "\"state\":\"ready\",\"said\":\"Account 1 is limited for 2 h 5 min. Account 2 (work) had its key refused "
                       "with 401. Account 3 (spare) answers next. Account 2 (work) was asked last. " HOW "\"");
    fail_on(&world, "3", 429, "{}", "90");
    char limited[128];
    snprintf(limited, sizeof limited, "\"until\":%.0f", world_clock + 90000);
    expect_row(&world, "\"state\":\"limited\"");
    expect_row(&world, limited);
    expect_row(&world, "Account 3 (spare) is limited for 2 min.");
    world_clock = began;
    world_close(&world);
}

#define ACCOUNT_LISTED(id, label) "{\"id\":\"" id "\",\"label\":\"" label "\","
#define WITH_A_KEY "\"credential\":\"key\"}"

/** Beside what the provider says of them all, for a list that has a row for each. */
static void each_account_is_listed_beside_its_provider(void) {
    connector_world world;
    const given paused = {"open", NULL, NULL, NULL};
    const given listed = {NULL, NULL, NULL, NULL};
    double began = world_clock;
    char limited[256];
    open_with_three(&world);
    fail_on(&world, "1", 429, "{}", "7500");
    fail_on(&world, "2", 401, "{}", NULL);
    snprintf(limited, sizeof limited,
             "\"credential\":\"key\",\"accounts\":[" ACCOUNT_LISTED("1", "Account 1") "\"state\":\"limited\",\"until\":%.0f," WITH_A_KEY,
             world_clock + 7500000);
    expect_row(&world, limited);
    expect_row(&world, ACCOUNT_LISTED("2", "Account 2 (work)") "\"state\":\"problem\",\"said\":\"the key was refused with 401\","
                       "\"fix\":\"set a new key\"," WITH_A_KEY);
    expect_row(&world, ACCOUNT_LISTED("3", "Account 3 (spare)") "\"state\":\"ready\",\"said\":\"key saved\"," WITH_A_KEY "]");
    char *answered = done(&world, "list", listed);
    CHECK(strstr(answered, KEY_ONE) == NULL && strstr(answered, KEY_TWO) == NULL && strstr(answered, KEY_THREE) == NULL);
    cJSON_free(answered);
    expect_done(&world, "pause", paused, "\"provider\":\"open\"");
    expect_row(&world, "\"state\":\"paused\",\"said\":\"paused\",\"credential\":\"key\",\"accounts\":["
                       ACCOUNT_LISTED("1", "Account 1") "\"state\":\"paused\",\"said\":\"paused\"," WITH_A_KEY);
    expect_done(&world, "resume", paused, "\"provider\":\"open\"");
    world_set(&world, "{\"providers\": [{\"id\": \"open\", \"baseUrl\": \"https://moved.example/v1\", \"format\": \"openai\", "
                      "\"models\": [\"small\"]}]}");
    expect_row(&world, "\"credential\":\"missing\",\"accounts\":[" ACCOUNT_LISTED("1", "Account 1")
                       "\"state\":\"problem\",\"said\":\"no key saved for this address\",\"fix\":\"set its key\","
                       "\"credential\":\"missing\"}");
    world_set(&world, "{\"providers\": []}");
    expect_done(&world, "list", listed, "\"fix\":\"add the provider again, or remove the key\",\"credential\":\"key\"}]");
    world_clock = began;
    world_close(&world);
}

static void a_provider_whose_accounts_all_need_the_user_says_so(void) {
    connector_world world;
    world_open(&world);
    add_account(&world, "work", KEY_TWO);
    fail_on(&world, "1", 402, "{}", NULL);
    fail_on(&world, "2", 401, "{}", NULL);
    expect_row(&world, "\"state\":\"problem\",\"said\":\"Account 1 has no credit left. Account 2 (work) had its key refused with "
                       "401. Account 2 (work) was asked last. " HOW "\"");
    expect_row(&world, "\"fix\":\"set a new key, top an account up at the vendor, or add another\"");
    world_close(&world);
}

static void one_account_limited_for_one_of_its_models_says_so(void) {
    connector_world world;
    world_open(&world);
    fail_on(&world, NULL, 429, "{}", "60");
    expect_row(&world, "\"state\":\"limited\"");
    world_set(&world, "{\"providers\": [{\"id\": \"open\", \"baseUrl\": \"https://open.example/v1\", \"format\": \"openai\", "
                      "\"models\": [\"small\", \"large\"]}]}");
    expect_row(&world, "\"state\":\"ready\",\"said\":\"key saved, limited for small for 1 min\"");
    world_close(&world);
}

static void one_account_without_credit_says_so(void) {
    connector_world world;
    forebay_connector_handle_answer answer;
    world_open(&world);
    fail_on(&world, NULL, 402, "{}", NULL);
    expect_row(&world, "\"state\":\"problem\",\"said\":\"the account has no credit left\",\"fix\":\"top it up at the vendor, then try again\"");
    ask_on(&world, NULL, 200, OPENAI_WHOLE, NULL, &answer);
    expect_own_failure(&answer, 402, "FOREBAY_REPLY_API_ERROR", "has no credit left");
    world_release(&world, &answer);
    world_close(&world);
}

int main(void) {
    spisor_json_use_library_allocator();
    the_first_free_one_answers_and_the_first_comes_back();
    one_that_is_free_again_in_a_moment_is_waited_for_by_every_request();
    with_all_limited_nothing_is_sent_and_the_first_end_is_told();
    a_named_account_is_asked_alone();
    a_refused_account_rests_while_another_answers();
    an_account_without_credit_rests_ten_minutes_or_until_the_user_says_so();
    a_wait_the_vendor_names_is_a_limit_whatever_its_code_says();
    an_account_a_vendor_refuses_a_model_is_asked_last_for_that_model();
    a_limit_rests_the_account_for_the_model_that_was_asked();
    a_shorter_limit_does_not_shorten_the_one_that_runs();
    a_clock_set_back_keeps_what_was_left_of_each_model_s_limit();
    two_windows_that_meet_one_limit_go_on_alike();
    lists_no_account_that_cannot_be_asked();
    refuses_a_call_for_the_accounts_it_cannot_read();
    an_account_is_added_behind_the_others();
    the_first_account_added_to_an_provider_without_a_key_is_its_first();
    an_account_that_cannot_be_used_is_refused_and_not_kept();
    a_key_typed_into_another_field_is_not_repeated();
    two_that_add_at_once_are_told_what_is_there_by_then();
    an_add_that_fails_leaves_no_key();
    a_lost_store_hides_no_key();
    a_damaged_store_is_told_and_mended_when_the_user_acts();
    a_store_that_cannot_be_read_is_not_called_damaged_and_not_replaced();
    trying_again_brings_no_removed_account_back();
    an_action_says_what_it_waits_for();
    a_key_is_set_for_the_account_the_user_names();
    the_user_says_which_account_is_asked_first();
    a_removed_account_takes_its_key_with_it();
    a_limit_of_an_account_removed_meanwhile_brings_it_not_back();
    the_keys_of_a_removed_provider_are_removed_together();
    the_provider_says_how_each_account_stands_and_which_is_next();
    each_account_is_listed_beside_its_provider();
    a_provider_whose_accounts_all_need_the_user_says_so();
    one_account_limited_for_one_of_its_models_says_so();
    one_account_without_credit_says_so();
    return check_summary("accounts_test");
}
