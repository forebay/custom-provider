#ifndef CUSTOM_PROVIDER_ENDPOINT_SIZES_H
#define CUSTOM_PROVIDER_ENDPOINT_SIZES_H

#include <stdint.h>

#include "spisor/value.h"

/** The most tokens a size may name, past what any model takes, so a number with digits too many is told. */
#define ENDPOINT_MOST_TOKENS 100000000

/** What a model takes and writes at most, in tokens, each 0 when nothing names one. */
typedef struct endpoint_sizes {
    uint64_t context;
    uint64_t output;
    /** The first member whose value is no size, static text, NULL when there is none. */
    const char *wrong_member;
} endpoint_sizes;

/** The size a value names, 0 for NULL and for one that names none. */
uint64_t endpoint_size_of(const spisor_value *value);

/** Reads the `context` and `output` of a record. */
endpoint_sizes endpoint_sizes_read(const spisor_value *record);

#endif
