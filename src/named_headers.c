#include "named_headers.h"

#include <string.h>

#include "spisor/allocation.h"
#include "text.h"

#define IN_TEXT(number) #number
#define SHAPE_RULE(most)                                                                                            \
    "headers must be a list of at most " IN_TEXT(most) " records, each a name and either its value or, in from, the " \
    "names of the application's headers it is taken from"
#define RESERVED_RULE                                                                                               \
    "a header may not be one that carries a key or that the request itself needs, such as authorization, cookie, "  \
    "host or content-type"

/** Those no provider may name, as what it sends or as what it takes: an application's login is for its own server. */
static const char *const RESERVED[] = {"authorization",      "proxy-authorization", "x-api-key",
                                       "x-goog-api-key",     "cookie",              "host",
                                       "connection",         "content-type",        "content-length",
                                       "content-encoding",   "transfer-encoding",   "accept-encoding",
                                       "keep-alive",         "proxy-connection",    "te",
                                       "trailer",            "upgrade",             "expect",
                                       "anthropic-version",  "anthropic-beta"};

static const char *text_member(const spisor_value *record, const char *key) {
    const spisor_value *value = spisor_value_member(record, key, strlen(key));
    return value != NULL && value->kind == SPISOR_VALUE_TEXT ? value->text : NULL;
}

/** Whether the name says that the header carries what opens an account. */
static int names_a_secret(const char *name) {
    static const char *const PARTS[] = {"key", "token", "auth", "secret", "cookie", "password", "credential"};
    for (; *name != '\0'; name++) {
        for (size_t index = 0; index < sizeof PARTS / sizeof *PARTS; index++) {
            if (text_starts_with(name, PARTS[index])) {
                return 1;
            }
        }
    }
    return 0;
}

static int is_reserved(const char *name) {
    if (names_a_secret(name)) {
        return 1;
    }
    for (size_t index = 0; index < sizeof RESERVED / sizeof *RESERVED; index++) {
        if (text_equals_ignoring_case(name, RESERVED[index])) {
            return 1;
        }
    }
    return 0;
}

static const char *name_problem(const char *name) {
    if (name == NULL || !text_is_name(name)) {
        return SHAPE_RULE(NAMED_HEADERS_MOST);
    }
    return is_reserved(name) ? RESERVED_RULE : NULL;
}

static const char *from_problem(const spisor_value *from) {
    if (from->kind != SPISOR_VALUE_LIST || from->count == 0) {
        return SHAPE_RULE(NAMED_HEADERS_MOST);
    }
    const char *problem = NULL;
    for (size_t index = 0; problem == NULL && index < from->count; index++) {
        const spisor_value *name = &from->items[index];
        problem = name_problem(name->kind == SPISOR_VALUE_TEXT ? name->text : NULL);
    }
    return problem;
}

static const char *header_problem(const spisor_value *header) {
    const spisor_value *from = spisor_value_member(header, "from", strlen("from"));
    const spisor_value *value = spisor_value_member(header, "value", strlen("value"));
    if (header->kind != SPISOR_VALUE_RECORD || header->count != 2 || (from == NULL) == (value == NULL)) {
        return SHAPE_RULE(NAMED_HEADERS_MOST);
    }
    const char *problem = name_problem(text_member(header, "name"));
    if (problem != NULL) {
        return problem;
    }
    if (from != NULL) {
        return from_problem(from);
    }
    return value->kind == SPISOR_VALUE_TEXT && text_is_header_value(value->text) ? NULL
                                                                                 : SHAPE_RULE(NAMED_HEADERS_MOST);
}

const char *named_headers_problem(const spisor_value *setting) {
    if (setting == NULL) {
        return NULL;
    }
    if (setting->kind != SPISOR_VALUE_LIST || setting->count > NAMED_HEADERS_MOST) {
        return SHAPE_RULE(NAMED_HEADERS_MOST);
    }
    const char *problem = NULL;
    for (size_t index = 0; problem == NULL && index < setting->count; index++) {
        problem = header_problem(&setting->items[index]);
    }
    return problem;
}

static const char *sent_by_client(const char *name, const forebay_pair *headers, size_t count) {
    for (size_t index = 0; index < count; index++) {
        const forebay_pair *header = &headers[index];
        if (header->name != NULL && header->value != NULL && text_equals_ignoring_case(header->name, name) &&
            text_is_header_value(header->value)) {
            return header->value;
        }
    }
    return NULL;
}

static const char *value_of(const spisor_value *header, const forebay_pair *client_headers, size_t count) {
    const spisor_value *from = spisor_value_member(header, "from", strlen("from"));
    const char *value = from == NULL ? text_member(header, "value") : NULL;
    for (size_t index = 0; from != NULL && value == NULL && index < from->count; index++) {
        value = sent_by_client(from->items[index].text, client_headers, count);
    }
    return value;
}

int named_headers_build(const spisor_value *setting, const forebay_pair *client_headers, size_t client_header_count,
                        named_headers *headers) {
    memset(headers, 0, sizeof *headers);
    for (size_t index = 0; setting != NULL && index < setting->count; index++) {
        const spisor_value *header = &setting->items[index];
        const char *value = value_of(header, client_headers, client_header_count);
        if (value == NULL) {
            continue;
        }
        char *line = text_joined(text_member(header, "name"), ": ", value, NULL);
        if (line == NULL) {
            named_headers_release(headers);
            return 0;
        }
        headers->lines[headers->count++] = line;
    }
    return 1;
}

void named_headers_release(named_headers *headers) {
    for (size_t index = 0; index < headers->count; index++) {
        spisor_memory_release(headers->lines[index]);
    }
    memset(headers, 0, sizeof *headers);
}

/** The names the header at `index` of the setting is taken from, NULL for one with a value of its own. */
static const spisor_value *sources_of(const spisor_value *setting, size_t index) {
    return spisor_value_member(&setting->items[index], "from", strlen("from"));
}

size_t named_headers_asked_count(const spisor_value *setting) {
    size_t count = 0;
    for (size_t index = 0; setting != NULL && index < setting->count; index++) {
        const spisor_value *from = sources_of(setting, index);
        count += from == NULL ? 0 : from->count;
    }
    return count;
}

const char *named_headers_asked(const spisor_value *setting, size_t index) {
    for (size_t header = 0; header < setting->count; header++) {
        const spisor_value *from = sources_of(setting, header);
        size_t count = from == NULL ? 0 : from->count;
        if (index < count) {
            return from->items[index].text;
        }
        index -= count;
    }
    return NULL;
}
