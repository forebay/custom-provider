#ifndef CUSTOM_CONNECTOR_RESPONSE_EVENTS_H
#define CUSTOM_CONNECTOR_RESPONSE_EVENTS_H

/** @file A whole response as the events a stream of it would have been, for a server that ignores `stream`. */

#include "forebay/ir.h"
#include "spisor/status.h"
#include "spisor/value.h"

/** The one note the message delta carries on, as a record of its own. */
typedef struct delta_note {
    spisor_entry entry;
    spisor_value extensions;
} delta_note;

typedef struct response_events {
    forebay_ir_event *events;
    size_t count;
    delta_note *note;
} response_events;

/**
 * The response's events, which point into it: its start, each block's start, its content in one delta and its end, then
 * the stop reason with the usage and the stop sequence noted, and the stop. A tool use's start keeps the call's own
 * extensions, as a Gemini stream's does. Freed with response_events_release; OK or OUT_OF_MEMORY.
 */
spisor_status response_events_make(const forebay_ir_response *response, response_events *made);

/** Frees the events and leaves them empty; empty ones do nothing. */
void response_events_release(response_events *made);

#endif
