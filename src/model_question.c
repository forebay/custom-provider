#include "model_question.h"

#include <stdio.h>
#include <string.h>

#include "endpoint_keys.h"
#include "endpoint_origin.h"
#include "endpoint_rules.h"
#include "listed_models.h"
#include "spisor/allocation.h"
#include "spisor/definition.h"
#include "spisor/json_value.h"
#include "text.h"
#include "upstream_call.h"

#define CORRECT_FIX "correct it and send it again, since nothing was saved"
#define ANSWER_MILLISECONDS 20000
#define ANSWER_BYTES (16u * 1024 * 1024)
#define MOST_PAGES 20
#define STATUS_BYTES 40
/** A token no request carries, so that cancelling one never ends a question. */
#define QUESTION_TOKEN UINT64_MAX

/** One question under way: what is asked, with which key, and what came of it. */
typedef struct question {
    const custom_provider *provider;
    const endpoint *item;
    const char *key;
    /** The entry's `modelsAt`, NULL for the format's own way. */
    const spisor_value *listed_at;
    cJSON *choices;
    size_t listed;
    /** Why it did not say its models, freed with the question; NULL when it did or was not asked. */
    char *why;
} question;

static const spisor_value *member(const spisor_value *record, const char *key) {
    return record == NULL ? NULL : spisor_value_member(record, key, strlen(key));
}

static const char *text_member(const spisor_value *record, const char *key) {
    const spisor_value *value = member(record, key);
    return value != NULL && value->kind == SPISOR_VALUE_TEXT ? value->text : NULL;
}

/** Refuses with `detail`, which it frees. */
static spisor_status refuse_with(spisor_refusal *refusal, char *detail, const char *fix) {
    spisor_status status = detail == NULL ? SPISOR_OUT_OF_MEMORY : spisor_refuse(refusal, detail, fix);
    spisor_memory_release(detail);
    return status;
}

static spisor_status say_why(question *asked, const char *why) {
    asked->why = spisor_memory_duplicate_text(why);
    return asked->why == NULL ? SPISOR_OUT_OF_MEMORY : SPISOR_OK;
}

/** Whether the url is on the host the endpoint's key is for, into `*is_same`; 0 out of memory. */
static int check_origin(const endpoint *item, const char *url, int *is_same) {
    char *served = NULL;
    char *listed = NULL;
    int whole = endpoint_origin(item->base_url, &served) && endpoint_origin(url, &listed);
    *is_same = whole && served != NULL && listed != NULL && strcmp(served, listed) == 0;
    spisor_memory_release(served);
    spisor_memory_release(listed);
    return whole;
}

/** The base url without the slashes at its end and `/models` after it; NULL out of memory. */
static char *models_url(const endpoint *item) {
    size_t length = strlen(item->base_url);
    while (length > 0 && item->base_url[length - 1] == '/') {
        length--;
    }
    char *base = spisor_memory_allocate(length + 1);
    if (base == NULL) {
        return NULL;
    }
    memcpy(base, item->base_url, length);
    base[length] = '\0';
    char *url = text_joined(base, "/models", NULL);
    spisor_memory_release(base);
    return url;
}

/**
 * Where the models are asked for, NULL for nowhere; 0 out of memory.
 *
 * @implNote The entry's address counts only where the key goes anyway: a user may have changed the endpoint's.
 */
static int find_url(question *asked, char **url) {
    const endpoint *item = asked->item;
    const spisor_value *listed_at = member(item->service, "modelsAt");
    const char *listed = text_member(listed_at, "url");
    int is_same = 0;
    *url = NULL;
    if (listed != NULL && !check_origin(item, listed, &is_same)) {
        return 0;
    }
    if (is_same) {
        asked->listed_at = listed_at;
        *url = spisor_memory_duplicate_text(listed);
        return *url != NULL;
    }
    if (item->service != NULL && listed == NULL) {
        return 1;
    }
    *url = models_url(item);
    return *url != NULL;
}

/** `text` as a query's value has it, freed by the caller; NULL out of memory. */
static char *query_value(const char *text) {
    static const char DIGITS[] = "0123456789ABCDEF";
    char *encoded = spisor_memory_allocate(strlen(text) * 3 + 1);
    char *to = encoded;
    for (; encoded != NULL && *text != '\0'; text++) {
        const char one[] = {*text, '\0'};
        if (text_is_name(one)) {
            *to++ = *text;
        } else {
            *to++ = '%';
            *to++ = DIGITS[(unsigned char)*text >> 4];
            *to++ = DIGITS[(unsigned char)*text & 15];
        }
    }
    if (encoded != NULL) {
        *to = '\0';
    }
    return encoded;
}

/** The url of the page after `answer`, NULL when it names none; 0 out of memory. */
static int find_next(const question *asked, const spisor_value *answer, const char *url, char **next) {
    const spisor_value *after = member(asked->listed_at, "next");
    const char *place = text_member(after, "path");
    const char *token = place == NULL ? NULL : text_member(answer, place);
    *next = NULL;
    if (token == NULL || *token == '\0') {
        return 1;
    }
    char *value = query_value(token);
    *next = value == NULL ? NULL : text_joined(url, "?", text_member(after, "parameter"), "=", value, NULL);
    spisor_memory_release(value);
    return *next != NULL;
}

static spisor_status refuse_key(const question *asked, spisor_refusal *refusal) {
    return refuse_with(refusal, text_joined(asked->item->id, " does not accept the key", NULL),
                       "check that the whole key was copied and that it is one for this service, then send it again");
}

/** Adds what the body lists and finds the next page; a body that is no list says why. */
static spisor_status take_models(question *asked, const upstream_body *body, const char *url, char **next) {
    cJSON *parsed = cJSON_ParseWithLength(body->bytes, body->length);
    spisor_value_tree tree = SPISOR_INIT(spisor_value_tree);
    spisor_status status = parsed == NULL ? SPISOR_OK : spisor_value_of_json(parsed, &tree);
    int is_read = parsed != NULL;
    size_t added = 0;
    cJSON_Delete(parsed);
    if (status == SPISOR_OK && is_read &&
        !listed_models_add(asked->item, asked->item->service, asked->listed_at, &tree.root, asked->choices, &added)) {
        status = SPISOR_OUT_OF_MEMORY;
    }
    asked->listed += added;
    if (status == SPISOR_OK && asked->listed == 0) {
        status = say_why(asked, "its answer lists none that can be used here");
    } else if (status == SPISOR_OK && added > 0 && !find_next(asked, &tree.root, url, next)) {
        status = SPISOR_OUT_OF_MEMORY;
    }
    spisor_value_release(&tree);
    return status;
}

static spisor_status take_answer(question *asked, upstream_call *call, const char *url, char **next, spisor_refusal *refusal) {
    int64_t answered = call->response.status;
    if (answered == 401 || answered == 403) {
        return refuse_key(asked, refusal);
    }
    if (answered < 200 || answered > 299) {
        char why[STATUS_BYTES];
        snprintf(why, sizeof why, "it answered with status %lld", (long long)answered);
        return say_why(asked, why);
    }
    upstream_body body = {NULL, 0};
    spisor_refusal unheard = SPISOR_INIT(spisor_refusal);
    upstream_reading read = upstream_call_read_whole(call, ANSWER_BYTES, &body, &unheard);
    spisor_status status = SPISOR_OUT_OF_MEMORY;
    if (read == UPSTREAM_READ_WHOLE) {
        status = take_models(asked, &body, url, next);
    } else if (read != UPSTREAM_READ_OUT_OF_MEMORY) {
        status = say_why(asked, "its answer broke off");
    }
    spisor_refusal_release(&unheard);
    spisor_memory_release(body.bytes);
    return status;
}

static spisor_status send_question(question *asked, upstream_call *call, const char *address, const char *url, char **next,
                                   spisor_refusal *refusal) {
    const upstream_sending sending = {NULL, ANSWER_MILLISECONDS, ANSWER_MILLISECONDS, asked->item->id};
    upstream_request request;
    spisor_refusal given = SPISOR_INIT(spisor_refusal);
    if (!upstream_question_build(asked->item, asked->key, address, &request)) {
        return SPISOR_OUT_OF_MEMORY;
    }
    spisor_status status = upstream_call_open(call, &request, &sending, &given);
    upstream_request_release(&request);
    if (status == SPISOR_OK) {
        status = take_answer(asked, call, url, next, refusal);
    } else if (status != SPISOR_OUT_OF_MEMORY) {
        status = say_why(asked, given.detail == NULL ? "it could not be reached" : given.detail);
    }
    spisor_refusal_release(&given);
    return status;
}

/** Asks for one page and finds the next one's address; ended by the provider's end. */
static spisor_status ask_page(question *asked, const char *address, const char *url, char **next, spisor_refusal *refusal) {
    upstream_call call;
    spisor_refusal given = SPISOR_INIT(spisor_refusal);
    memset(&call, 0, sizeof call);
    spisor_status status =
        upstream_call_begin(&call, asked->provider->hooks.http, asked->provider->calls, QUESTION_TOKEN, &given);
    if (status == SPISOR_OK) {
        status = send_question(asked, &call, address, url, next, refusal);
    }
    if (status != SPISOR_OUT_OF_MEMORY && upstream_call_cancelled(&call)) {
        spisor_refusal_release(refusal);
        status = spisor_refuse(refusal, PROVIDER_STOPPED_MESSAGE, NULL);
    }
    upstream_call_close(&call);
    spisor_refusal_release(&given);
    return status;
}

static spisor_status ask_service(question *asked, spisor_refusal *refusal) {
    char *url = NULL;
    if (!find_url(asked, &url)) {
        return SPISOR_OUT_OF_MEMORY;
    }
    char *address = url == NULL ? NULL : spisor_memory_duplicate_text(url);
    spisor_status status = url != NULL && address == NULL ? SPISOR_OUT_OF_MEMORY : SPISOR_OK;
    for (int page = 0; status == SPISOR_OK && address != NULL && page < MOST_PAGES; page++) {
        char *next = NULL;
        status = ask_page(asked, address, url, &next, refusal);
        spisor_memory_release(address);
        address = next;
    }
    spisor_memory_release(address);
    spisor_memory_release(url);
    return status;
}

/** What the user is asked, freed by the caller; NULL out of memory. */
static char *words_of(const question *asked) {
    const char *name = asked->item->label != NULL && *asked->item->label != '\0' ? asked->item->label : asked->item->id;
    int has_choices = cJSON_GetArraySize(asked->choices) > 0;
    if (has_choices && (asked->listed > 0 || asked->why == NULL)) {
        return text_joined("Which models of ", name, " do you want to use?", NULL);
    }
    return text_joined(name, " did not say which models it has", asked->why == NULL ? "" : ": ",
                       asked->why == NULL ? "" : asked->why,
                       has_choices ? ". These are known; which do you want to use?"
                                   : ". Type their names as it spells them, with commas between them.",
                       NULL);
}

static spisor_status say_question(question *asked, cJSON *answer) {
    char *words = words_of(asked);
    cJSON *ask = words == NULL ? NULL : cJSON_AddObjectToObject(answer, "ask");
    int whole = ask != NULL && cJSON_AddStringToObject(ask, "input", "models") != NULL &&
                cJSON_AddStringToObject(ask, "say", words) != NULL;
    spisor_memory_release(words);
    if (whole && cJSON_GetArraySize(asked->choices) > 0) {
        whole = cJSON_AddItemToObject(ask, "choices", asked->choices);
        asked->choices = whole ? NULL : asked->choices;
    }
    return whole ? SPISOR_OK : SPISOR_OUT_OF_MEMORY;
}

/** The service's own list with the entry's models marked in it, else the entry's. */
static spisor_status ask_for_models(question *asked, cJSON *answer, spisor_refusal *refusal) {
    asked->choices = cJSON_CreateArray();
    if (asked->choices == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    spisor_status status = ask_service(asked, refusal);
    if (status == SPISOR_OK) {
        int whole = asked->listed > 0 ? known_models_mark(asked->item->service, asked->choices)
                                      : known_models_add(asked->item->service, asked->choices);
        status = whole ? say_question(asked, answer) : SPISOR_OUT_OF_MEMORY;
    }
    cJSON_Delete(asked->choices);
    spisor_memory_release(asked->why);
    return status;
}

static spisor_status refuse_endpoint(const char *id, const endpoint *found, spisor_refusal *refusal) {
    char *detail = found == NULL ? text_joined("the endpoints setting holds no endpoint called ", id, NULL)
                                 : text_joined("the endpoint ", id, " cannot be used: ", found->problem, NULL);
    return refuse_with(refusal, detail, CORRECT_FIX);
}

static spisor_status ask_of(const custom_provider *provider, const endpoint *item, const char *key, cJSON *answer,
                            spisor_refusal *refusal) {
    question asked;
    memset(&asked, 0, sizeof asked);
    asked.provider = provider;
    asked.item = item;
    spisor_status status = endpoint_key_choose(item, key, &asked.key, refusal);
    return status == SPISOR_OK ? ask_for_models(&asked, answer, refusal) : status;
}

spisor_status model_question_ask(const custom_provider *provider, const char *endpoint, const char *key, cJSON *answer,
                                 spisor_refusal *refusal) {
    const provider_hooks *hooks = &provider->hooks;
    provider_settings settings;
    spisor_status status = provider_settings_read(&hooks->settings, hooks->http, &settings, refusal);
    if (status == SPISOR_OK) {
        const struct endpoint *item = endpoint_named(&settings.endpoints, endpoint);
        status = item == NULL || (item->problem != NULL && !endpoint_lacks_models_alone(item))
                     ? refuse_endpoint(endpoint, item, refusal)
                     : ask_of(provider, item, key, answer, refusal);
    }
    provider_settings_release(&settings);
    return status;
}
