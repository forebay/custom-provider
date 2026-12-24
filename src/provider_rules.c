#include "provider_rules.h"

#include <stdio.h>
#include <string.h>

#include "named_headers.h"
#include "spisor/allocation.h"
#include "text.h"
#include "upstream_request.h"

#define LONGEST_ID 128
#define PORT_DIGITS 5
#define PLACE_BYTES 40
#define IN_TEXT(number) #number
#define SIZE_RULE(most) " must be a whole number of tokens from 1 to " IN_TEXT(most)
#define MODELS_RULE "at least one model id is required"
#define EFFORTS_RULE "efforts must be a list of " EFFORT_NAMES ", those the model takes"
#define SAMPLING_RULE                                                                                               \
    "sampling must be true or false: whether the model takes temperature and top_p though it may think"
#define UNKNOWN_MODEL_MEMBER " is none of a model's, which are id, context, output, efforts and sampling"
#define UNKNOWN_PROVIDER_MEMBER                                                                                     \
    " is none of a provider's, which are id, label, baseUrl, format, dialect, service, headers, context, "    \
    "output, efforts, sampling and models"

static int is_blank(const char *text) {
    return text == NULL || text[strspn(text, " \t\r\n")] == '\0';
}

static const char *id_problem(const char *id) {
    if (is_blank(id)) {
        return "provider id is required";
    }
    if (!text_is_name(id)) {
        return "provider id may only use letters, numbers, dot, dash and underscore";
    }
    return strlen(id) > LONGEST_ID ? "provider id may have at most 128 characters" : NULL;
}

/** The text after `scheme` and `://`, the scheme compared ignoring case; NULL for a url of another scheme. */
static const char *after_scheme(const char *url, const char *scheme) {
    for (; *scheme != '\0'; scheme++, url++) {
        if (*url != *scheme && *url != *scheme - 'a' + 'A') {
            return NULL;
        }
    }
    return strncmp(url, "://", 3) == 0 ? url + 3 : NULL;
}

/** Whether the authority of `length` bytes is `host` alone or with a port after it. */
static int is_host(const char *authority, size_t length, const char *host) {
    size_t host_length = strlen(host);
    if (length < host_length || (length > host_length && authority[host_length] != ':')) {
        return 0;
    }
    for (size_t index = 0; index < host_length; index++) {
        char character = authority[index];
        char lower = character >= 'A' && character <= 'Z' ? (char)(character - 'A' + 'a') : character;
        if (lower != host[index]) {
            return 0;
        }
    }
    return 1;
}

static int is_loopback(const char *authority, size_t length) {
    return is_host(authority, length, "localhost") || is_host(authority, length, "127.0.0.1") ||
           is_host(authority, length, "[::1]");
}

/** Whether an authority names a host, with nothing after it or a port of digits. */
static int is_authority(const char *authority, size_t length) {
    const char *end = authority + length;
    const char *bracket = length > 0 && authority[0] == '[' ? memchr(authority, ']', length) : NULL;
    if (length > 0 && authority[0] == '[' && bracket == NULL) {
        return 0;
    }
    const char *host_end = bracket != NULL ? bracket + 1 : memchr(authority, ':', length);
    if (host_end == NULL || host_end == end) {
        return length > 0;
    }
    size_t digits = strspn(host_end + 1, "0123456789");
    return host_end != authority && *host_end == ':' && digits > 0 && digits <= PORT_DIGITS &&
           host_end + 1 + digits == end;
}

static int names_a_scheme(const char *url) {
    const char *colon = strstr(url, "://");
    return colon != NULL && colon != url && strcspn(url, "/?#") > (size_t)(colon - url);
}

static const char *base_url_problem(const char *url, int in_clear) {
    if (is_blank(url)) {
        return "base URL is required";
    }
    const char *plain = after_scheme(url, "http");
    const char *authority = plain != NULL ? plain : after_scheme(url, "https");
    if (!text_is_visible(url) || strchr(url, '\\') != NULL || (authority == NULL && !names_a_scheme(url))) {
        return "base URL is not a valid URL";
    }
    if (authority == NULL) {
        return "base URL must be http or https";
    }
    size_t length = strcspn(authority, "/?#");
    if (memchr(authority, '@', length) != NULL) {
        return "base URL may not carry a user name or a password: the key is set with the set-key action";
    }
    if (!is_authority(authority, length)) {
        return "base URL is not a valid URL";
    }
    if (strpbrk(authority, "?#") != NULL) {
        return "base URL may not carry a query or a fragment, since each request's path is added at its end";
    }
    return plain == NULL || in_clear || is_loopback(authority, length)
               ? NULL
               : "base URL must be https, except on localhost, 127.0.0.1 and [::1] and at an address of your own "
                 "network, written as in http://192.168.1.5";
}

const char *provider_model_problem(const provider *served, const char *model) {
    if (is_blank(model)) {
        return "a model id is empty or no text";
    }
    return upstream_model_problem(served->format, model);
}

/** The model as the provider lists it, NULL for one it does not. */
static const provider_model *model_named(const provider *served, const char *model) {
    for (size_t index = 0; index < served->model_count; index++) {
        if (strcmp(served->models[index].id, model) == 0) {
            return &served->models[index];
        }
    }
    return NULL;
}

uint64_t provider_most_output(const provider *served, const char *model) {
    const provider_model *listed = model_named(served, model);
    return listed == NULL ? served->sizes.output : listed->sizes.output;
}

int provider_takes_sampling(const provider *served, const char *model) {
    const provider_model *listed = model_named(served, model);
    return listed == NULL ? served->sampling.is_taken : listed->sampling.is_taken;
}

effort_list provider_efforts(const provider *served, const char *model) {
    const provider_model *listed = model_named(served, model);
    return listed == NULL ? served->efforts : listed->efforts;
}

static const char *models_problem(const provider *item) {
    if (item->model_count == 0) {
        return MODELS_RULE;
    }
    const char *problem = NULL;
    for (size_t index = 0; problem == NULL && index < item->model_count; index++) {
        problem = provider_model_problem(item, item->models[index].id);
    }
    return problem;
}

static const provider *earlier_with_id_of(const provider_list *list, size_t index) {
    const char *id = list->items[index].id;
    for (size_t earlier = 0; earlier < index; earlier++) {
        if (list->items[earlier].id != NULL && text_equals_ignoring_case(list->items[earlier].id, id)) {
            return &list->items[earlier];
        }
    }
    return NULL;
}

int provider_is_older(const provider *item) {
    return item->dialect != NULL && strcmp(item->dialect, PROVIDER_DIALECT_OLDER) == 0;
}

static const char *dialect_problem(const provider *item) {
    if (is_blank(item->dialect)) {
        return NULL;
    }
    if (!provider_is_older(item)) {
        return "dialect may only be " PROVIDER_DIALECT_OLDER ", or left out";
    }
    return item->format == wire_format_named("openai") ? NULL : "dialect is for the openai format alone";
}

/** The fixed text of the first rule after the id's the provider breaks, NULL when it breaks none. */
static const char *serving_problem(const provider *item) {
    const char *problem = base_url_problem(item->base_url, item->clear_note != NULL);
    problem = problem != NULL ? problem : dialect_problem(item);
    problem = problem != NULL ? problem : named_headers_problem(item->headers);
    return problem != NULL ? problem : models_problem(item);
}

/**
 * Says what is wrong with the members of one record, `place` before it, which is empty for the provider itself: one
 * that is unknown, no size, no list of efforts or no word on sampling; 0 out of memory.
 */
static int check_record(const char *place, size_t unknown, const char *unknown_rule, const provider_sizes *sizes,
                        const effort_list *efforts, const sampling_word *sampling, char **problem) {
    if (unknown == 0 && sizes->wrong_member == NULL && !efforts->is_wrong && !sampling->is_wrong) {
        return 1;
    }
    int is_placed = place[0] != '\0';
    if (unknown != 0) {
        char member[PLACE_BYTES];
        snprintf(member, sizeof member, "member number %llu", (unsigned long long)unknown);
        *problem = text_joined(place, is_placed ? ": " : "", member, unknown_rule, NULL);
    } else if (sizes->wrong_member != NULL) {
        *problem = text_joined(place, is_placed ? "." : "", sizes->wrong_member, SIZE_RULE(PROVIDER_MOST_TOKENS), NULL);
    } else {
        *problem = text_joined(place, is_placed ? "." : "", efforts->is_wrong ? EFFORTS_RULE : SAMPLING_RULE, NULL);
    }
    return *problem != NULL;
}

/** Checks the provider's own members, then each model's; 0 out of memory. */
static int check_members(const provider *item, char **problem) {
    int checked = check_record("", item->unknown_member, UNKNOWN_PROVIDER_MEMBER, &item->sizes, &item->efforts,
                               &item->sampling, problem);
    for (size_t index = 0; checked && *problem == NULL && index < item->model_count; index++) {
        const provider_model *model = &item->models[index];
        char place[PLACE_BYTES];
        snprintf(place, sizeof place, "models[%llu]", (unsigned long long)index);
        checked = check_record(place, model->unknown_member, UNKNOWN_MODEL_MEMBER, &model->sizes, &model->efforts,
                               &model->sampling, problem);
    }
    return checked;
}

int provider_check(const provider_list *list, size_t index, char **problem) {
    const provider *item = &list->items[index];
    const char *fixed = id_problem(item->id);
    const provider *earlier = fixed == NULL ? earlier_with_id_of(list, index) : NULL;
    if (earlier != NULL) {
        *problem = text_joined("there is already a provider called ", earlier->id, NULL);
        return *problem != NULL;
    }
    if (fixed == NULL && item->format == NULL) {
        const char *rule = item->format_name == NULL ? "format is required, one of " : "format is none of ";
        *problem = text_joined(rule, wire_format_names(), NULL);
        return *problem != NULL;
    }
    fixed = fixed != NULL ? fixed : serving_problem(item);
    if (fixed == NULL) {
        *problem = NULL;
        return check_members(item, problem);
    }
    *problem = spisor_memory_duplicate_text(fixed);
    return *problem != NULL;
}

int provider_has_valid_id(const char *id) {
    return id_problem(id) == NULL;
}

int provider_lacks_models_alone(const provider *item) {
    return item->problem != NULL && strcmp(item->problem, MODELS_RULE) == 0;
}

const char *provider_warning(const provider *item) {
    return item->problem != NULL ? NULL : item->clear_note;
}

const provider *provider_named(const provider_list *list, const char *id) {
    for (size_t index = 0; index < list->count; index++) {
        if (list->items[index].id != NULL && strcmp(list->items[index].id, id) == 0) {
            return &list->items[index];
        }
    }
    return NULL;
}

/** Fills the resolution for `id`, the part before the slash, whose provider may be missing or unusable. */
static int resolve_id(const provider_list *list, const char *id, provider_resolution *resolution) {
    const provider *found = provider_named(list, id);
    resolution->is_gone = found == NULL || found->problem != NULL;
    if (found == NULL) {
        resolution->problem = text_joined("custom-connector: unknown provider ", id, NULL);
    } else if (found->problem != NULL) {
        resolution->problem = text_joined("custom-connector: provider ", id, " cannot be used: ", found->problem, NULL);
    } else {
        const char *problem = provider_model_problem(found, resolution->model);
        if (problem == NULL) {
            resolution->provider = found;
            return 1;
        }
        resolution->problem = text_joined("custom-connector: ", problem, NULL);
    }
    return resolution->problem != NULL;
}

int provider_resolve(const provider_list *list, const char *model, provider_resolution *resolution) {
    memset(resolution, 0, sizeof *resolution);
    const char *slash = strchr(model, '/');
    if (slash == NULL) {
        resolution->problem = text_joined("custom-connector: model must be <provider>/<model>, got: ", model, NULL);
        return resolution->problem != NULL;
    }
    char *id = spisor_memory_duplicate_text(model);
    if (id == NULL) {
        return 0;
    }
    id[slash - model] = '\0';
    resolution->model = slash + 1;
    int whole = resolve_id(list, id, resolution);
    spisor_memory_release(id);
    return whole;
}
