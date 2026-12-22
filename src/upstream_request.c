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
#define ANTHROPIC_BETA "anthropic-beta"

static int is_format(const wire_format *format, const char *name) {
    return format != NULL && strcmp(format->name, name) == 0;
}

const char *upstream_model_problem(const wire_format *format, const char *model) {
    return is_format(format, GEMINI) && !text_is_name(model)
               ? "a gemini model id may only use letters, numbers, dot, dash and underscore"
               : NULL;
}

/** The endpoint's base url without the slashes it ends with, freed by the caller; NULL out of memory. */
static char *base_of(const endpoint *served) {
    char *base = spisor_memory_duplicate_text(served->base_url);
    size_t length = base == NULL ? 0 : strlen(base);
    while (length > 0 && base[length - 1] == '/') {
        base[--length] = '\0';
    }
    return base;
}

static char *url_of(const upstream_target *target) {
    char *base = base_of(target->endpoint);
    char *url = NULL;
    if (base == NULL) {
        return NULL;
    }
    if (is_format(target->endpoint->format, GEMINI)) {
        const char *method = target->stream ? ":streamGenerateContent?alt=sse" : ":generateContent";
        url = text_joined(base, "/models/", target->model, method, NULL);
    } else if (is_format(target->endpoint->format, ANTHROPIC)) {
        url = text_joined(base, "/messages", NULL);
    } else {
        url = text_joined(base, "/chat/completions", NULL);
    }
    spisor_memory_release(base);
    return url;
}

static const char *key_header(const wire_format *format) {
    if (is_format(format, GEMINI)) {
        return "x-goog-api-key: ";
    }
    return is_format(format, ANTHROPIC) ? "x-api-key: " : "Authorization: Bearer ";
}

static int is_header_value(const char *value) {
    const char *at = value;
    while (*at >= ' ' && *at <= '~') {
        at++;
    }
    return at != value && *at == '\0';
}

/** The betas the client asked for, which its body's members may need; NULL when it named none a header can carry. */
static const char *beta_of(const upstream_target *target) {
    const char *beta = NULL;
    for (size_t index = 0; index < target->client_header_count; index++) {
        const forebay_pair *header = &target->client_headers[index];
        if (header->name != NULL && header->value != NULL && text_equals_ignoring_case(header->name, ANTHROPIC_BETA)) {
            beta = is_header_value(header->value) ? header->value : NULL;
        }
    }
    return beta;
}

static int add_anthropic_headers(const upstream_target *target, upstream_request *request) {
    request->header_lines[request->header_line_count++] = ANTHROPIC_VERSION_LINE;
    const char *beta = beta_of(target);
    if (beta == NULL) {
        return 1;
    }
    request->beta_line = text_joined(ANTHROPIC_BETA ": ", beta, NULL);
    request->header_lines[request->header_line_count++] = request->beta_line;
    return request->beta_line != NULL;
}

int upstream_request_build(const upstream_target *target, upstream_request *request) {
    memset(request, 0, sizeof *request);
    request->url = url_of(target);
    request->secret_line = text_joined(key_header(target->endpoint->format), target->key, NULL);
    int built = request->url != NULL && request->secret_line != NULL &&
                (!is_format(target->endpoint->format, ANTHROPIC) || add_anthropic_headers(target, request));
    if (!built) {
        upstream_request_release(request);
    }
    return built;
}

void upstream_request_release(upstream_request *request) {
    if (request->secret_line != NULL) {
        spisor_overwrite(request->secret_line, strlen(request->secret_line));
    }
    spisor_memory_release(request->secret_line);
    spisor_memory_release(request->beta_line);
    spisor_memory_release(request->url);
    memset(request, 0, sizeof *request);
}
