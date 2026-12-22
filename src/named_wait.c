#include "named_wait.h"

#include <math.h>
#include <string.h>

#include "cJSON.h"
#include "naula/json.h"
#include "text.h"
#include "vendor_time.h"

#define RATE_LIMITED_STATUS 429
#define MOST_WAIT_MILLISECONDS (31 * 86400000.0)
/** Earlier than any time in milliseconds a server sends, later than any it sends in seconds. */
#define EARLIEST_MILLISECOND_TIME 100000000000.0
#define RETRY_INFO "type.googleapis.com/google.rpc.RetryInfo"
#define SPEND_CAP_REACHED "enforced_spend_limit_reached"

typedef int (*time_reader)(const char *text, double *milliseconds);

/** A vendor's limit: the header its reset is in, a wait or a time as `is_wait` says, and what is left of it. */
typedef struct vendor_limit {
    const char *reset;
    const char *remaining;
    time_reader read;
    int is_wait;
} vendor_limit;

#define OPENAI_RESET(name) "x-ratelimit-reset-" name
#define OPENAI_REMAINING(name) "x-ratelimit-remaining-" name
#define ANTHROPIC_RESET(name) "anthropic-ratelimit-" name "-reset"
#define ANTHROPIC_REMAINING(name) "anthropic-ratelimit-" name "-remaining"

/** Every limit the two vendors document, given to `openai` or `anthropic` by its name in their headers. */
#define EVERY_LIMIT(openai, anthropic)                                                                              \
    openai("requests"), openai("tokens"), openai("project-tokens"), anthropic("requests"), anthropic("tokens"),     \
        anthropic("input-tokens"), anthropic("output-tokens")

#define OPENAI_LIMIT(name) {OPENAI_RESET(name), OPENAI_REMAINING(name), vendor_time_read_duration, 1}
#define ANTHROPIC_LIMIT(name) {ANTHROPIC_RESET(name), ANTHROPIC_REMAINING(name), vendor_time_read_rfc3339, 0}
#define OPENAI_HEADERS(name) OPENAI_RESET(name), OPENAI_REMAINING(name)
#define ANTHROPIC_HEADERS(name) ANTHROPIC_RESET(name), ANTHROPIC_REMAINING(name)

static const vendor_limit LIMITS[] = {EVERY_LIMIT(OPENAI_LIMIT, ANTHROPIC_LIMIT)};

#define LIMIT_COUNT (sizeof LIMITS / sizeof LIMITS[0])

const char *const *named_wait_header_names(size_t *count) {
    static const char *const NAMES[] = {"retry-after-ms", "x-ratelimit-reset",
                                        EVERY_LIMIT(OPENAI_HEADERS, ANTHROPIC_HEADERS)};
    *count = sizeof NAMES / sizeof NAMES[0];
    return NAMES;
}

static const forebay_pair *header_named(const wait_source *source, const char *name) {
    for (size_t index = 0; index < source->header_count; index++) {
        if (text_equals_ignoring_case(source->headers[index].name, name)) {
            return &source->headers[index];
        }
    }
    return NULL;
}

static int read_header(const wait_source *source, const char *name, time_reader read, double *milliseconds) {
    const forebay_pair *header = header_named(source, name);
    return header != NULL && read(header->value, milliseconds);
}

/** @implNote No refusal is asked for: every header has a name and a value and `now` is a clock's, so none can come. */
static spisor_status read_reset(const wire_services *formats, const forebay_pair *headers, size_t count, double now,
                                double *until) {
    const forebay_anthropic_definition *anthropic = formats->anthropic;
    forebay_anthropic_reset_argument argument = SPISOR_INIT(forebay_anthropic_reset_argument);
    forebay_anthropic_reset_answer answer = SPISOR_INIT(forebay_anthropic_reset_answer);
    argument.headers = headers;
    argument.header_count = count;
    argument.now = now;
    if (anthropic->reset_time(anthropic->context, &argument, &answer, NULL) == SPISOR_OUT_OF_MEMORY) {
        return SPISOR_OUT_OF_MEMORY;
    }
    *until = answer.has_reset_at == 1 ? answer.reset_at : *until;
    return SPISOR_OK;
}

/** @implNote `retry-after` is read again alone, since a subscription's reset is read before it also when gone by. */
static spisor_status read_retry_after(const wire_services *formats, const wait_source *source, double now,
                                      double *until) {
    const forebay_pair *retry_after = header_named(source, "retry-after");
    double wait = 0;
    spisor_status status = read_reset(formats, source->headers, source->header_count, now, until);
    if (status == SPISOR_OK && *until <= now && retry_after != NULL) {
        status = read_reset(formats, retry_after, 1, now, until);
    }
    if (status != SPISOR_OK || *until > now) {
        return status;
    }
    if (read_header(source, "retry-after-ms", vendor_time_read_milliseconds, &wait)) {
        *until = now + wait;
    } else {
        read_header(source, "retry-after", vendor_time_read_http_date, until);
    }
    return SPISOR_OK;
}

/** Whether something is left of the limit, by a number above 0; one that says nothing of it may be used up. */
static int has_room(const wait_source *source, const vendor_limit *limit) {
    double left = 0;
    return read_header(source, limit->remaining, vendor_time_read_milliseconds, &left) && left > 0;
}

/** Reads when the limit gives more; 0 when it does not say or that has passed. */
static int read_limit(const wait_source *source, const vendor_limit *limit, double now, double *reset) {
    if (!read_header(source, limit->reset, limit->read, reset)) {
        return 0;
    }
    *reset += limit->is_wait ? now : 0;
    return *reset > now;
}

/** The latest reset of the limits that are used up, else the soonest of all: each then had room for the request. */
static void read_limits(const wait_source *source, double now, double *until) {
    double latest_used_up = 0;
    double soonest = 0;
    for (size_t index = 0; index < LIMIT_COUNT; index++) {
        double reset = 0;
        if (!read_limit(source, &LIMITS[index], now, &reset)) {
            continue;
        }
        if (!has_room(source, &LIMITS[index])) {
            latest_used_up = fmax(latest_used_up, reset);
        }
        soonest = soonest == 0 ? reset : fmin(soonest, reset);
    }
    *until = latest_used_up > 0 ? latest_used_up : soonest;
}

static void read_openrouter(const wait_source *source, double *until) {
    double reset = 0;
    if (read_header(source, "x-ratelimit-reset", vendor_time_read_milliseconds, &reset) &&
        reset >= EARLIEST_MILLISECOND_TIME) {
        *until = reset;
    }
}

static const cJSON *member(const cJSON *object, const char *key) {
    return cJSON_GetObjectItemCaseSensitive(object, key);
}

static int is_text(const cJSON *json, const char *text) {
    return cJSON_IsString(json) && strcmp(json->valuestring, text) == 0;
}

/** Anthropic's 429 at a monthly spend cap names no wait, but its documented end is the next month's first moment. */
static void read_spend_cap(const cJSON *error, double now, double *until) {
    if (is_text(member(member(error, "details"), "error_code"), SPEND_CAP_REACHED)) {
        *until = vendor_time_next_month(now);
    }
}

static void read_retry_info(const cJSON *error, double now, double *until) {
    const cJSON *detail = NULL;
    double wait = 0;
    cJSON_ArrayForEach(detail, member(error, "details")) {
        const cJSON *delay = member(detail, "retryDelay");
        if (is_text(member(detail, "@type"), RETRY_INFO) && cJSON_IsString(delay) &&
            vendor_time_read_duration(delay->valuestring, &wait)) {
            *until = now + wait;
        }
    }
}

/** The body's `error`, of its first item when it is a list, as a stream's failure is sent; NULL for none. */
static const cJSON *error_of(const cJSON *body) {
    return member(cJSON_IsArray(body) ? cJSON_GetArrayItem(body, 0) : body, "error");
}

/** Reads what only the limit's own headers and body say, past `now` only when it finds a wait. */
static void read_rest(const wait_source *source, const cJSON *body, double now, double *until) {
    const cJSON *error = error_of(body);
    if (source->status == RATE_LIMITED_STATUS) {
        read_spend_cap(error, now, until);
        if (*until <= now) {
            read_limits(source, now, until);
        }
        if (*until <= now) {
            read_openrouter(source, until);
        }
    }
    if (*until <= now) {
        read_retry_info(error, now, until);
    }
}

spisor_status named_wait_read(const wire_services *formats, const wait_source *source, double now, int *named,
                              double *until) {
    double latest = now + MOST_WAIT_MILLISECONDS;
    *until = 0;
    spisor_status status = read_retry_after(formats, source, now, until);
    if (status == SPISOR_OK && *until <= now) {
        cJSON *body = NULL;
        const char *reason = NULL;
        const char *text = source->body == NULL ? "" : source->body;
        if (naula_json_parse((const uint8_t *)text, strlen(text), &body, &reason) == NAULA_OUT_OF_MEMORY) {
            status = SPISOR_OUT_OF_MEMORY;
        } else {
            read_rest(source, body, now, until);
        }
        cJSON_Delete(body);
    }
    *named = status == SPISOR_OK && *until > now;
    *until = *named ? (*until < latest ? *until : latest) : 0;
    return status;
}
