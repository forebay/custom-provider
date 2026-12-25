#ifndef CUSTOM_CONNECTOR_TEST_ANSWERS_H
#define CUSTOM_CONNECTOR_TEST_ANSWERS_H

/** @file What the connector's answers are expected to be, for the tests that call it over world.h. */

#include "connector_call.h"
#include "world.h"

#include "forebay/routing.h"

static inline const char *text_member(const cJSON *json, const char *key) {
    return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(json, key));
}

static inline const char *header_of(const forebay_ir_failure *failure, const char *name) {
    for (size_t index = 0; index < failure->header_count; index++) {
        if (strcmp(failure->headers[index].name, name) == 0) {
            return failure->headers[index].value;
        }
    }
    return NULL;
}

/** Expects a failure of the connector's own: `status`, a body of `reply_kind` and a message holding `part`. */
static inline void expect_own_failure(const forebay_connector_handle_answer *answer, uint32_t status,
                                      const char *reply_kind, const char *part) {
    if (answer->kind != FOREBAY_CONNECTOR_HANDLE_FAILURE) {
        check_fail(part, "expected a failure, got kind %u: %s", answer->kind,
                   answer->message == NULL ? "(no message)" : answer->message);
        return;
    }
    cJSON *body = cJSON_Parse(answer->failure->body);
    const char *kind = text_member(body, "reply_kind");
    const char *message = text_member(body, "message");
    const char *type = header_of(answer->failure, "content-type");
    if (answer->failure->status != status || kind == NULL || strcmp(kind, reply_kind) != 0 || message == NULL ||
        strstr(message, part) == NULL || type == NULL || strcmp(type, "application/json") != 0) {
        check_fail(part, "expected %u %s, got %u %s", status, reply_kind, answer->failure->status,
                   answer->failure->body);
    }
    cJSON_Delete(body);
}

static inline void expect_thrown(const forebay_connector_handle_answer *answer, const char *message) {
    if (answer->kind != FOREBAY_CONNECTOR_HANDLE_THROWN || answer->message == NULL ||
        strcmp(answer->message, message) != 0) {
        check_fail(message, "expected it thrown, got kind %u: %s", answer->kind,
                   answer->message == NULL ? "(no message)" : answer->message);
    }
}

static inline void expect_wait(const forebay_connector_handle_answer *answer, double milliseconds) {
    const forebay_ir_failure *failure = answer->failure;
    if (failure == NULL || failure->has_retry_after != 1 || failure->retry_after_milliseconds != milliseconds) {
        check_fail("a wait", "expected %.0f ms, got %s%.0f", milliseconds,
                   failure != NULL && failure->has_retry_after ? "" : "none, ",
                   failure == NULL ? 0 : failure->retry_after_milliseconds);
    }
}

/** Whether routing, which falls back to a proxy's next connector on a rate limit alone, reads the failure as one. */
static inline int routing_falls_back_on(const forebay_ir_failure *failure) {
    const forebay_routing_definition *routing = forebay_routing_definition_of();
    forebay_outcome_argument argument = SPISOR_INIT(forebay_outcome_argument);
    forebay_outcome_answer answer = SPISOR_INIT(forebay_outcome_answer);
    argument.status = failure->status;
    argument.headers = failure->headers;
    argument.header_count = failure->header_count;
    argument.now = world_clock;
    argument.has_retry_after = failure->has_retry_after;
    argument.retry_after_milliseconds = failure->retry_after_milliseconds;
    CHECK(routing->outcome(routing->context, &argument, &answer, NULL) == SPISOR_OK);
    return answer.rate_limited == 1;
}

/** Expects the next request for `model` to be answered 429 without being sent, its key freeing in `wait`. */
static inline void expect_cooling(connector_world *world, const char *model, double wait) {
    forebay_connector_handle_answer answer;
    int opened = world->http.opened;
    CHECK(world_handle(world, model, 0, 1, &answer) == SPISOR_OK);
    expect_own_failure(&answer, 429, "FOREBAY_REPLY_RATE_LIMITED", "is cooling down");
    expect_wait(&answer, wait);
    CHECK(world->http.opened == opened);
    CHECK(answer.failure != NULL && routing_falls_back_on(answer.failure));
    world_release(world, &answer);
}

/** Expects `model` to be served whole when the upstream answers 200 and `body`. */
static inline void expect_served(connector_world *world, const char *model, const char *body) {
    forebay_connector_handle_answer answer;
    const char *chunks[] = {body};
    world_script(world, 200, chunks, 1);
    CHECK(world_handle(world, model, 0, 1, &answer) == SPISOR_OK);
    if (answer.kind != FOREBAY_CONNECTOR_HANDLE_RESPONSE) {
        check_fail(model, "was not served but answered kind %u: %s", answer.kind,
                   answer.failure == NULL ? "(no failure)" : answer.failure->body);
    }
    world_release(world, &answer);
}

/** The stream a request for `model` under `token` is answered with, the rest of the answer released. */
static inline forebay_connector_stream *open_stream(connector_world *world, const char *model, uint64_t token) {
    forebay_connector_handle_answer answer;
    CHECK(world_handle(world, model, 1, token, &answer) == SPISOR_OK);
    CHECK(answer.kind == FOREBAY_CONNECTOR_HANDLE_STREAM && answer.stream != NULL);
    forebay_connector_stream *stream = answer.stream;
    world_release(world, &answer);
    return stream;
}

/** What reading a stream to its end gave: how it ended, the text of its events, and its failure. */
typedef struct read_reply {
    uint32_t ended;
    char text[256];
    char failure[256];
} read_reply;

/** Adds a text delta's text, an error's message and "." for the message's stop. */
static inline void add_said(read_reply *reply, const forebay_ir_event *event) {
    size_t used = strlen(reply->text);
    const char *said = event->kind == FOREBAY_IR_EVENT_TEXT_DELTA     ? event->text
                       : event->kind == FOREBAY_IR_EVENT_ERROR        ? event->message
                       : event->kind == FOREBAY_IR_EVENT_MESSAGE_STOP ? "."
                                                                      : "";
    snprintf(reply->text + used, sizeof reply->text - used, "%s", said);
}

static inline void read_stream(connector_world *world, forebay_connector_stream *stream, read_reply *reply) {
    memset(reply, 0, sizeof *reply);
    while (reply->ended == 0) {
        forebay_connector_next_answer next = SPISOR_INIT(forebay_connector_next_answer);
        CHECK(connector_next(world->definition, stream, &next) == SPISOR_OK);
        if (next.kind == FOREBAY_CONNECTOR_NEXT_EVENT) {
            add_said(reply, next.event);
        } else {
            reply->ended = next.kind;
            snprintf(reply->failure, sizeof reply->failure, "%s", next.failure == NULL ? "" : next.failure);
        }
    }
}

static inline void end_stream(connector_world *world, forebay_connector_stream *stream) {
    world->definition->release_stream(world->definition->context, stream);
}

#endif
