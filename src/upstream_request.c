#include "upstream_request.h"

#include <string.h>

#include "spisor/allocation.h"
#include "spisor/definition.h"
#include "text.h"

/**
 * @implNote Pinned to 2023-06-01 and not 2026-10-21, whose Messages API refuses every request carrying `temperature`,
 * `top_p` or `top_k`, which a client of another format sends and the anthropic service writes.
 */
#define ANTHROPIC_VERSION_LINE "anthropic-version: 2023-06-01"
#define GEMINI "gemini"
#define ANTHROPIC "anthropic"
#define RESPONSES "openai-responses"
#define ANTHROPIC_BETA "anthropic-beta"

static int is_format(const wire_format *format, const char *name) {
    return format != NULL && strcmp(format->name, name) == 0;
}

const char *upstream_model_problem(const wire_format *format, const char *model) {
    return is_format(format, GEMINI) && !text_is_name(model)
               ? "a gemini model id may only use letters, numbers, dot, dash and underscore"
               : NULL;
}

const char *upstream_client_header(const provider *asked) {
    return is_format(asked->format, ANTHROPIC) ? ANTHROPIC_BETA : NULL;
}

/** The provider's base url without the slashes it ends with, freed by the caller; NULL out of memory. */
static char *base_of(const provider *served) {
    char *base = spisor_memory_duplicate_text(served->base_url);
    size_t length = base == NULL ? 0 : strlen(base);
    while (length > 0 && base[length - 1] == '/') {
        base[--length] = '\0';
    }
    return base;
}

static char *url_of(const upstream_target *target) {
    char *base = base_of(target->provider);
    char *url = NULL;
    if (base == NULL) {
        return NULL;
    }
    if (is_format(target->provider->format, GEMINI)) {
        const char *method = target->stream ? ":streamGenerateContent?alt=sse" : ":generateContent";
        url = text_joined(base, "/models/", target->model, method, NULL);
    } else if (is_format(target->provider->format, ANTHROPIC)) {
        url = text_joined(base, "/messages", NULL);
    } else if (is_format(target->provider->format, RESPONSES)) {
        url = text_joined(base, "/responses", NULL);
    } else {
        url = text_joined(base, "/chat/completions", NULL);
    }
    spisor_memory_release(base);
    return url;
}

/** The beginning of the line a key is sent in. */
static const char *key_line_as(const char *key_as) {
    if (strcmp(key_as, "x-api-key") == 0) {
        return "x-api-key: ";
    }
    return strcmp(key_as, "x-goog-api-key") == 0 ? "x-goog-api-key: " : "Authorization: Bearer ";
}

static const char *key_line(const wire_format *format) {
    if (is_format(format, GEMINI)) {
        return key_line_as("x-goog-api-key");
    }
    return key_line_as(is_format(format, ANTHROPIC) ? "x-api-key" : "bearer");
}

static int names_betas(const forebay_pair *header) {
    return header->name != NULL && header->value != NULL && text_equals_ignoring_case(header->name, ANTHROPIC_BETA) &&
           text_is_header_value(header->value);
}

/** Adds the betas of one more of the client's headers to the line; 0 out of memory, the line then as it was. */
static int add_betas(upstream_request *request, const char *betas) {
    char *line = request->beta_line == NULL ? text_joined(ANTHROPIC_BETA ": ", betas, NULL)
                                            : text_joined(request->beta_line, ",", betas, NULL);
    if (line == NULL) {
        return 0;
    }
    spisor_memory_release(request->beta_line);
    request->beta_line = line;
    return 1;
}

/** Adds the version, and every beta the client named that a header can carry, which its body's members may need. */
static int add_anthropic_headers(const upstream_target *target, upstream_request *request) {
    request->header_lines[request->header_line_count++] = ANTHROPIC_VERSION_LINE;
    for (size_t index = 0; index < target->client_header_count; index++) {
        const forebay_pair *header = &target->client_headers[index];
        if (names_betas(header) && !add_betas(request, header->value)) {
            return 0;
        }
    }
    if (request->beta_line != NULL) {
        request->header_lines[request->header_line_count++] = request->beta_line;
    }
    return 1;
}

static int add_named_headers(const upstream_target *target, upstream_request *request) {
    if (!named_headers_build(target->provider->headers, target->client_headers, target->client_header_count,
                             &request->named)) {
        return 0;
    }
    for (size_t index = 0; index < request->named.count; index++) {
        request->header_lines[request->header_line_count++] = request->named.lines[index];
    }
    return 1;
}

/** Adds the key and every header to a request whose url is set; 0 out of memory, or without a url, with `request` empty. */
static int add_headers(const upstream_target *target, const char *line, upstream_request *request) {
    request->secret_line = text_joined(line, target->key, NULL);
    int built = request->url != NULL && request->secret_line != NULL &&
                (!is_format(target->provider->format, ANTHROPIC) || add_anthropic_headers(target, request)) &&
                add_named_headers(target, request);
    if (!built) {
        upstream_request_release(request);
    }
    return built;
}

int upstream_request_build(const upstream_target *target, upstream_request *request) {
    memset(request, 0, sizeof *request);
    request->method = "POST";
    request->url = url_of(target);
    return add_headers(target, key_line(target->provider->format), request);
}

int upstream_question_build(const provider *asked, const char *key, const char *key_as, const char *url,
                            upstream_request *request) {
    const upstream_target target = {asked, NULL, 0, key, NULL, 0};
    memset(request, 0, sizeof *request);
    request->method = "GET";
    request->url = spisor_memory_duplicate_text(url);
    return add_headers(&target, key_as == NULL ? key_line(asked->format) : key_line_as(key_as), request);
}

void upstream_request_release(upstream_request *request) {
    if (request->secret_line != NULL) {
        spisor_overwrite(request->secret_line, strlen(request->secret_line));
    }
    spisor_memory_release(request->secret_line);
    spisor_memory_release(request->beta_line);
    named_headers_release(&request->named);
    spisor_memory_release(request->url);
    memset(request, 0, sizeof *request);
}
