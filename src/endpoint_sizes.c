#include "endpoint_sizes.h"

#include <string.h>

uint64_t endpoint_size_of(const spisor_value *value) {
    int is_size = value != NULL && value->kind == SPISOR_VALUE_NUMBER && value->number >= 1 &&
                  value->number <= ENDPOINT_MOST_TOKENS && value->number == (double)(uint64_t)value->number;
    return is_size ? (uint64_t)value->number : 0;
}

/** The size `record` names under `key`, 0 when it names none, `wrong_member` kept when it is no size. */
static uint64_t read_size(const spisor_value *record, const char *key, const char **wrong_member) {
    const spisor_value *value = spisor_value_member(record, key, strlen(key));
    uint64_t size = endpoint_size_of(value);
    if (value != NULL && size == 0 && *wrong_member == NULL) {
        *wrong_member = key;
    }
    return size;
}

endpoint_sizes endpoint_sizes_read(const spisor_value *record) {
    endpoint_sizes sizes = {0, 0, NULL};
    sizes.context = read_size(record, "context", &sizes.wrong_member);
    sizes.output = read_size(record, "output", &sizes.wrong_member);
    return sizes;
}
