#ifndef CUSTOM_CONNECTOR_EFFORT_H
#define CUSTOM_CONNECTOR_EFFORT_H

#include "forebay/ir.h"
#include "spisor/value.h"
#include "wire_format.h"

/** Every effort a setting may name, from the least to the most, as a refusal lists them. */
#define EFFORT_NAMES "none, minimal, low, medium, high, xhigh and max"

/** The efforts a model takes, a bit for each, the least the lowest. */
typedef struct effort_list {
    uint32_t levels;
    /** 1 when the setting has a list, which is empty for a model that takes none. */
    int is_stated;
    /** 1 for a value that is no list of EFFORT_NAMES. */
    int is_wrong;
} effort_list;

/** Reads the `efforts` of a setting, NULL for one that has none. */
effort_list effort_list_read(const spisor_value *value);

/** The name of the effort at `index`, from the least; NULL past the most. */
const char *effort_name(size_t index);

/** Whether the list has the effort at `index`. */
int effort_is_listed(const effort_list *list, size_t index);

/**
 * Has the request name an effort the model takes: the one an application set, else the next lower one the model takes,
 * else its least. Thinking an application turned off is asked for as `none`, or as the least where the model has no
 * `none`; Anthropic's format says it in a member of its own.
 *
 * With no list the effort is taken out, since a server may refuse the request for it, except in Anthropic's format,
 * whose servers read it as the application's own does.
 *
 * @return whether an effort was taken out because the list does not say what to send for it.
 */
int effort_ask(forebay_ir_request *request, const effort_list *takes, const wire_format *format);

#endif
