#include "response_events.h"

#include <string.h>

#include "cJSON.h"
#include "spisor/allocation.h"
#include "spisor/json_value.h"
#include "spisor/json_write.h"

/** The message's start, its delta and its stop. */
#define MESSAGE_EVENTS 3
#define STOP_SEQUENCE_NOTE "$anthropic.stopSequenceRaw"
/** A block's start, its delta, a thinking's signature and the block's stop. */
#define MOST_BLOCK_EVENTS 4

static forebay_ir_event *add_event(response_events *made, uint32_t kind, uint64_t index) {
    forebay_ir_event *event = &made->events[made->count++];
    event->kind = kind;
    event->index = index;
    return event;
}

static int arrives_whole(const forebay_ir_block *block) {
    return block->kind != FOREBAY_IR_BLOCK_TEXT && block->kind != FOREBAY_IR_BLOCK_THINKING &&
           block->kind != FOREBAY_IR_BLOCK_TOOL_USE;
}

static void add_block_start(response_events *made, const forebay_ir_block *block, uint64_t index) {
    forebay_ir_event *start = add_event(made, FOREBAY_IR_EVENT_CONTENT_BLOCK_START, index);
    start->block_kind = block->kind;
    start->tool_use_id = block->id;
    start->tool_name = block->name;
    start->block = arrives_whole(block) ? block : NULL;
    start->extensions = block->kind == FOREBAY_IR_BLOCK_TOOL_USE ? block->extensions : NULL;
}

/** Adds a tool's input as the one text response_events_release frees. */
static spisor_status add_input(response_events *made, const forebay_ir_block *block, uint64_t index) {
    cJSON *input = NULL;
    spisor_status status = spisor_json_of_value(block->input, &input);
    if (status == SPISOR_OK) {
        char *text = spisor_json_stringify(input);
        add_event(made, FOREBAY_IR_EVENT_TOOL_INPUT_DELTA, index)->partial_json = text;
        status = text == NULL ? SPISOR_OUT_OF_MEMORY : SPISOR_OK;
    }
    cJSON_Delete(input);
    return status;
}

static spisor_status add_content(response_events *made, const forebay_ir_block *block, uint64_t index) {
    switch (block->kind) {
    case FOREBAY_IR_BLOCK_TEXT:
        add_event(made, FOREBAY_IR_EVENT_TEXT_DELTA, index)->text = block->text;
        return SPISOR_OK;
    case FOREBAY_IR_BLOCK_THINKING:
        add_event(made, FOREBAY_IR_EVENT_THINKING_DELTA, index)->text = block->text;
        if (block->signature != NULL) {
            add_event(made, FOREBAY_IR_EVENT_THINKING_SIGNATURE, index)->signature = block->signature;
        }
        return SPISOR_OK;
    case FOREBAY_IR_BLOCK_TOOL_USE:
        return add_input(made, block, index);
    default:
        return SPISOR_OK;
    }
}

static spisor_status add_blocks(response_events *made, const forebay_ir_response *response) {
    spisor_status status = SPISOR_OK;
    for (size_t index = 0; status == SPISOR_OK && index < response->content_count; index++) {
        const forebay_ir_block *block = &response->content[index];
        add_block_start(made, block, index);
        status = add_content(made, block, index);
        add_event(made, FOREBAY_IR_EVENT_CONTENT_BLOCK_STOP, index);
    }
    return status;
}

/** Keeps of the response's notes the one a stream tells at its end and no member holds: which stop sequence ended it. */
static void add_stop_sequence(response_events *made, const spisor_value *extensions, forebay_ir_event *delta) {
    const spisor_value *told =
        extensions == NULL ? NULL : spisor_value_member(extensions, STOP_SEQUENCE_NOTE, strlen(STOP_SEQUENCE_NOTE));
    if (told == NULL) {
        return;
    }
    made->note->entry.key = STOP_SEQUENCE_NOTE;
    made->note->entry.key_length = strlen(STOP_SEQUENCE_NOTE);
    made->note->entry.value = *told;
    made->note->extensions.kind = SPISOR_VALUE_RECORD;
    made->note->extensions.entries = &made->note->entry;
    made->note->extensions.count = 1;
    delta->extensions = &made->note->extensions;
}

spisor_status response_events_make(const forebay_ir_response *response, response_events *made) {
    size_t most = MESSAGE_EVENTS + MOST_BLOCK_EVENTS * response->content_count;
    made->count = 0;
    made->events = spisor_memory_allocate_zeroed(most, sizeof *made->events);
    made->note = spisor_memory_allocate_zeroed(1, sizeof *made->note);
    if (made->events == NULL || made->note == NULL) {
        response_events_release(made);
        return SPISOR_OUT_OF_MEMORY;
    }
    forebay_ir_event *start = add_event(made, FOREBAY_IR_EVENT_MESSAGE_START, 0);
    start->id = response->id;
    start->model = response->model;
    start->role = "assistant";
    spisor_status status = add_blocks(made, response);
    if (status != SPISOR_OK) {
        response_events_release(made);
        return status;
    }
    forebay_ir_event *delta = add_event(made, FOREBAY_IR_EVENT_MESSAGE_DELTA, 0);
    delta->stop_reason = response->stop_reason;
    delta->usage = response->usage;
    add_stop_sequence(made, response->extensions, delta);
    add_event(made, FOREBAY_IR_EVENT_MESSAGE_STOP, 0);
    return SPISOR_OK;
}

void response_events_release(response_events *made) {
    for (size_t index = 0; index < made->count; index++) {
        if (made->events[index].kind == FOREBAY_IR_EVENT_TOOL_INPUT_DELTA) {
            spisor_memory_release((char *)made->events[index].partial_json);
        }
    }
    spisor_memory_release(made->events);
    spisor_memory_release(made->note);
    made->note = NULL;
    made->events = NULL;
    made->count = 0;
}
