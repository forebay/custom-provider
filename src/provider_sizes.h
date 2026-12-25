#ifndef CUSTOM_CONNECTOR_PROVIDER_SIZES_H
#define CUSTOM_CONNECTOR_PROVIDER_SIZES_H

#include <stdint.h>

#include "spisor/value.h"

/** The most tokens a size may name, past what any model takes, so a number with digits too many is told. */
#define PROVIDER_MOST_TOKENS 100000000

/** What a model takes and writes at most, in tokens, each 0 when nothing names one. */
typedef struct provider_sizes {
    uint64_t context;
    uint64_t output;
    /** The first member whose value is no size, static text, NULL when there is none. */
    const char *wrong_member;
} provider_sizes;

/** The size a value names, 0 for NULL and for one that names none. */
uint64_t provider_size_of(const spisor_value *value);

/** Reads the `context` and `output` of a record. */
provider_sizes provider_sizes_read(const spisor_value *record);

#endif
