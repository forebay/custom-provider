#ifndef CUSTOM_CONNECTOR_TEST_FAKE_HTTP_H
#define CUSTOM_CONNECTOR_TEST_FAKE_HTTP_H

/**
 * @file
 * A runtime_http that sends nothing: it answers each open with the response a test scripts, records what it was
 * asked, and counts what is held of it, so a test sees a response, a chunk or a cancel that was never released. Of the
 * private network it knows FAKE_PRIVATE_URL alone.
 */

#include <stdio.h>
#include <string.h>

#include "runtime/http.h"
#include "spisor/allocation.h"
#include "spisor/mutex.h"
#include "threads.h"

#if defined(_WIN32)
#define fake_pause() Sleep(1)
#else
#include <sched.h>
#define fake_pause() sched_yield()
#endif

#define FAKE_TEXT_BYTES 4096
#define FAKE_MOST_HEADERS 4
#define FAKE_CANCELS 64
#define FAKE_ASKED_HEADERS 64
#define FAKE_PRIVATE_URL "http://192.168."
#define FAKE_CLEAR_NOTE "what the library tells of a url in clear"

struct runtime_http_cancel {
    int used;
    int cancelled;
};

/** The body of whatever the fake answered last, which its script holds. */
struct runtime_http_body {
    char unused;
};

/** What the next open is answered with. */
typedef struct fake_script {
    int64_t status;
    const char *header_names[FAKE_MOST_HEADERS];
    const char *header_values[FAKE_MOST_HEADERS];
    const char *const *chunks;
    size_t chunk_count;
    /** The reason `open` refuses with, NULL to answer. */
    const char *refuse_open;
    /** The reason `read` refuses with past the last chunk, NULL for the body's end. */
    const char *refuse_read;
    /** 1 for an `open`, or a `read` past the last chunk, that waits until its cancel is cancelled. */
    int hold_open;
    int hold_read;
    /** What every `read` past the last chunk answers until its cancel is cancelled, NULL for nothing. */
    const char *repeat_until_cancelled;
    /** Called once while the next open is answered, NULL for nothing, so a test can have more happen meanwhile. */
    void (*meanwhile)(void *data);
    void *meanwhile_data;
    /** What every open after the first is answered with, NULL for the same again. */
    const struct fake_script *then;
    int is_used;
} fake_script;

typedef struct fake_http {
    runtime_http definition;
    spisor_mutex lock;
    fake_script script;
    size_t next_chunk;
    struct runtime_http_cancel cancels[FAKE_CANCELS];
    struct runtime_http_cancel *serving;
    runtime_http_header headers[FAKE_ASKED_HEADERS];
    /** 1 for a `clear_note` that refuses, as one of a released scope does. */
    int refuse_clear_note;
    int opened;
    int waiting;
    int live_responses;
    int live_bodies;
    runtime_http_body response_body;
    int live_chunks;
    int live_cancels;
    char url[FAKE_TEXT_BYTES];
    char header_lines[FAKE_TEXT_BYTES];
    char secret_line[FAKE_TEXT_BYTES];
    char body[FAKE_TEXT_BYTES];
    char route_key[256];
    uint32_t idle_milliseconds;
    uint32_t deadline_milliseconds;
} fake_http;

static inline int fake_is_cancelled(fake_http *http, const struct runtime_http_cancel *cancel) {
    spisor_mutex_lock(&http->lock);
    int cancelled = cancel != NULL && cancel->cancelled;
    spisor_mutex_unlock(&http->lock);
    return cancelled;
}

static inline void fake_say_held(fake_http *http) {
    spisor_mutex_lock(&http->lock);
    http->waiting = 1;
    spisor_mutex_unlock(&http->lock);
}

static inline void fake_wait_for_cancel(fake_http *http, const struct runtime_http_cancel *cancel) {
    fake_say_held(http);
    while (!fake_is_cancelled(http, cancel)) {
        fake_pause();
    }
}

/** Waits until an open or a read of the fake is held. */
static inline void fake_wait_until_held(fake_http *http) {
    for (int held = 0; !held; fake_pause()) {
        spisor_mutex_lock(&http->lock);
        held = http->waiting;
        spisor_mutex_unlock(&http->lock);
    }
}

static inline void fake_record(fake_http *http, const runtime_http_request *request) {
    snprintf(http->url, sizeof http->url, "%s %s", request->method, request->url);
    http->header_lines[0] = '\0';
    for (size_t index = 0; index < request->header_line_count; index++) {
        size_t used = strlen(http->header_lines);
        snprintf(http->header_lines + used, sizeof http->header_lines - used, "%s\n", request->header_lines[index]);
    }
    snprintf(http->secret_line, sizeof http->secret_line, "%s",
             request->secret_header_line_count == 1 ? request->secret_header_lines[0] : "(not one line)");
    snprintf(http->body, sizeof http->body, "%.*s", (int)request->body_length, (const char *)request->body);
    snprintf(http->route_key, sizeof http->route_key, "%s", request->route_key == NULL ? "" : request->route_key);
    http->idle_milliseconds = request->idle_milliseconds;
    http->deadline_milliseconds = request->deadline_milliseconds;
}

static inline const char *fake_header_value(const fake_script *script, const char *name) {
    for (size_t index = 0; index < FAKE_MOST_HEADERS && script->header_names[index] != NULL; index++) {
        if (strcmp(script->header_names[index], name) == 0) {
            return script->header_values[index];
        }
    }
    return NULL;
}

/** Runs the script's `meanwhile`, the script put back as it was after it. */
static inline void fake_have_more_happen(fake_http *http) {
    fake_script script = http->script;
    if (script.meanwhile != NULL) {
        http->script.meanwhile = NULL;
        script.meanwhile(script.meanwhile_data);
        script.meanwhile = NULL;
        http->script = script;
    }
}

static inline spisor_status fake_open(void *context, const runtime_http_request *request,
                                      runtime_http_response *response, spisor_refusal *refusal) {
    fake_http *http = context;
    fake_record(http, request);
    http->opened++;
    if (http->script.is_used && http->script.then != NULL) {
        http->script = *http->script.then;
    }
    http->script.is_used = 1;
    fake_have_more_happen(http);
    if (http->script.refuse_open != NULL) {
        return spisor_refuse(refusal, http->script.refuse_open, "a fix the provider keeps to itself");
    }
    if (http->script.hold_open) {
        fake_wait_for_cancel(http, request->cancel);
    }
    if (fake_is_cancelled(http, request->cancel)) {
        return spisor_refuse(refusal, "the transfer was cancelled", NULL);
    }
    for (size_t index = 0; index < request->response_header_name_count; index++) {
        http->headers[index].name = request->response_header_names[index];
        http->headers[index].value = fake_header_value(&http->script, request->response_header_names[index]);
    }
    http->serving = request->cancel;
    http->next_chunk = 0;
    http->live_responses++;
    http->live_bodies++;
    response->status = http->script.status;
    response->headers = http->headers;
    response->header_count = request->response_header_name_count;
    response->body = &http->response_body;
    response->storage = http;
    return SPISOR_OK;
}

static inline spisor_status fake_chunk(fake_http *http, const char *text, runtime_http_chunk *chunk) {
    char *bytes = spisor_memory_duplicate_text(text);
    if (bytes == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    http->live_chunks++;
    chunk->bytes = (const uint8_t *)bytes;
    chunk->length = strlen(bytes);
    chunk->storage = bytes;
    return SPISOR_OK;
}

static inline spisor_status fake_read(void *context, runtime_http_body *body, runtime_http_chunk *chunk,
                                      spisor_refusal *refusal) {
    fake_http *http = context;
    if (body != &http->response_body) {
        return SPISOR_MALFORMED;
    }
    if (http->next_chunk == http->script.chunk_count && http->script.hold_read) {
        fake_wait_for_cancel(http, http->serving);
    }
    if (fake_is_cancelled(http, http->serving)) {
        return spisor_refuse(refusal, "the transfer was cancelled", NULL);
    }
    if (http->next_chunk < http->script.chunk_count) {
        spisor_status status = fake_chunk(http, http->script.chunks[http->next_chunk], chunk);
        http->next_chunk += status == SPISOR_OK;
        return status;
    }
    if (http->script.repeat_until_cancelled != NULL) {
        fake_say_held(http);
        return fake_chunk(http, http->script.repeat_until_cancelled, chunk);
    }
    return http->script.refuse_read == NULL ? SPISOR_NONE : spisor_refuse(refusal, http->script.refuse_read, NULL);
}

/** @implNote Allocates once, as a real cancel does, so running out of memory reaches it too. */
static inline spisor_status fake_open_cancel(void *context, runtime_http_cancel **cancel, spisor_refusal *refusal) {
    fake_http *http = context;
    (void)refusal;
    void *probe = spisor_memory_allocate(1);
    if (probe == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    spisor_memory_release(probe);
    spisor_mutex_lock(&http->lock);
    for (size_t index = 0; index < FAKE_CANCELS && *cancel == NULL; index++) {
        if (!http->cancels[index].used) {
            http->cancels[index].used = 1;
            http->cancels[index].cancelled = 0;
            *cancel = &http->cancels[index];
            http->live_cancels++;
        }
    }
    spisor_mutex_unlock(&http->lock);
    return SPISOR_OK;
}

static inline spisor_status fake_cancel(void *context, runtime_http_cancel *cancel, spisor_refusal *refusal) {
    fake_http *http = context;
    (void)refusal;
    spisor_mutex_lock(&http->lock);
    cancel->cancelled = 1;
    spisor_mutex_unlock(&http->lock);
    return SPISOR_OK;
}

static inline void fake_release_response(void *context, runtime_http_response *response) {
    fake_http *http = context;
    if (response->storage != NULL) {
        http->live_responses--;
        response->storage = NULL;
        response->headers = NULL;
        response->header_count = 0;
        response->body = NULL;
    }
}

static inline void fake_release_body(void *context, runtime_http_body *body) {
    fake_http *http = context;
    http->live_bodies -= body != NULL;
}

static inline void fake_release_chunk(void *context, runtime_http_chunk *chunk) {
    fake_http *http = context;
    if (chunk->storage != NULL) {
        http->live_chunks--;
        spisor_memory_release(chunk->storage);
        chunk->bytes = NULL;
        chunk->length = 0;
        chunk->storage = NULL;
    }
}

static inline void fake_release_cancel(void *context, runtime_http_cancel *cancel) {
    fake_http *http = context;
    spisor_mutex_lock(&http->lock);
    cancel->used = 0;
    http->live_cancels--;
    spisor_mutex_unlock(&http->lock);
}

static inline void fake_release_refusal(void *context, spisor_refusal *refusal) {
    (void)context;
    spisor_refusal_release(refusal);
}

static inline spisor_status fake_clear_note(void *context, const char *url, const char **note,
                                            spisor_refusal *refusal) {
    const fake_http *http = context;
    if (http->refuse_clear_note) {
        return spisor_refuse(refusal, "the scope was released", NULL);
    }
    *note = strncmp(url, FAKE_PRIVATE_URL, strlen(FAKE_PRIVATE_URL)) == 0 ? FAKE_CLEAR_NOTE : NULL;
    return *note == NULL ? SPISOR_NONE : SPISOR_OK;
}

static inline void fake_http_open(fake_http *http) {
    spisor_mutex unheld = SPISOR_MUTEX_INIT;
    memset(http, 0, sizeof *http);
    http->lock = unheld;
    http->definition.size = (uint32_t)sizeof http->definition;
    http->definition.context = http;
    http->definition.open = fake_open;
    http->definition.read = fake_read;
    http->definition.open_cancel = fake_open_cancel;
    http->definition.cancel = fake_cancel;
    http->definition.release_response = fake_release_response;
    http->definition.release_body = fake_release_body;
    http->definition.release_chunk = fake_release_chunk;
    http->definition.release_cancel = fake_release_cancel;
    http->definition.release_refusal = fake_release_refusal;
    http->definition.clear_note = fake_clear_note;
}

#endif
