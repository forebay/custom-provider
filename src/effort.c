#include "effort.h"

#include <string.h>

static const char *const NAMES[] = {"none", "minimal", "low", "medium", "high", "xhigh", "max"};

#define NAME_COUNT (sizeof NAMES / sizeof NAMES[0])

const char *effort_name(size_t index) {
    return index < NAME_COUNT ? NAMES[index] : NULL;
}

int effort_is_listed(const effort_list *list, size_t index) {
    return (list->levels >> index & 1u) != 0;
}

/** The place of a name from the least, NAME_COUNT for none of them. */
static size_t place_of(const char *name) {
    size_t index = 0;
    while (index < NAME_COUNT && (name == NULL || strcmp(NAMES[index], name) != 0)) {
        index++;
    }
    return index;
}

effort_list effort_list_read(const spisor_value *value) {
    effort_list list = {0, value != NULL, value != NULL && value->kind != SPISOR_VALUE_LIST};
    for (size_t index = 0; value != NULL && !list.is_wrong && index < value->count; index++) {
        const spisor_value *item = &value->items[index];
        size_t place = place_of(item->kind == SPISOR_VALUE_TEXT ? item->text : NULL);
        list.is_wrong = place == NAME_COUNT;
        list.levels |= list.is_wrong ? 0u : 1u << place;
    }
    return list;
}

/** The listed effort for the one at `place`: itself, else the next lower one, else the least; NULL for an empty list. */
static const char *nearest(const effort_list *takes, size_t place) {
    for (size_t index = place + 1; index > 0; index--) {
        if (effort_is_listed(takes, index - 1)) {
            return NAMES[index - 1];
        }
    }
    for (size_t index = place; index < NAME_COUNT; index++) {
        if (effort_is_listed(takes, index)) {
            return NAMES[index];
        }
    }
    return NULL;
}

int effort_ask(forebay_ir_request *request, const effort_list *takes, const wire_format *format) {
    int is_anthropic = format == wire_format_named("anthropic");
    int is_thinking_off = !is_anthropic && request->thinking != NULL && !request->thinking->enabled;
    size_t place = is_thinking_off && takes->is_stated ? 0 : place_of(request->effort);
    if (place < NAME_COUNT && takes->is_stated) {
        request->effort = nearest(takes, place);
        return 0;
    }
    if (request->effort == NULL || (is_anthropic && !takes->is_stated)) {
        return 0;
    }
    request->effort = NULL;
    return takes->levels != 0 || !takes->is_stated;
}
