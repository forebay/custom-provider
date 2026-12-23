#include "model_rests.h"

#include <string.h>

#include "spisor/allocation.h"
#include "text.h"

/** Told from a model's name by its space, which no name has. */
#define REFUSED_LANE "refused model "

void model_rests_free(model_rests *rests) {
    for (size_t index = 0; index < rests->count; index++) {
        spisor_memory_release(rests->items[index].model);
    }
    spisor_memory_release(rests->items);
    memset(rests, 0, sizeof *rests);
}

static int add_rest(model_rests *rests, const char *lane, double until) {
    model_rest *rest = &rests->items[rests->count];
    rest->is_refused = strncmp(lane, REFUSED_LANE, strlen(REFUSED_LANE)) == 0;
    rest->model = spisor_memory_duplicate_text(rest->is_refused ? lane + strlen(REFUSED_LANE) : lane);
    rest->until = until;
    rests->count += rest->model != NULL ? 1 : 0;
    return rest->model != NULL;
}

int model_rests_read(const spisor_value *record, double now, double went_back, model_rests *rests) {
    const spisor_value *lanes = spisor_value_member(record, MODEL_RESTS_MEMBER, strlen(MODEL_RESTS_MEMBER));
    size_t count = lanes != NULL && lanes->kind == SPISOR_VALUE_RECORD ? lanes->count : 0;
    memset(rests, 0, sizeof *rests);
    rests->items = spisor_memory_allocate_zeroed(count + 1, sizeof *rests->items);
    for (size_t index = 0; rests->items != NULL && index < count; index++) {
        const spisor_entry *lane = &lanes->entries[index];
        double until = lane->value.kind == SPISOR_VALUE_NUMBER ? lane->value.number - went_back : 0;
        if (until > now && !add_rest(rests, lane->key, until)) {
            return 0;
        }
    }
    return rests->items != NULL;
}

double model_rests_until(const model_rests *rests, const char *model, int is_refused) {
    for (size_t index = 0; index < rests->count; index++) {
        const model_rest *rest = &rests->items[index];
        if (rest->is_refused == is_refused && strcmp(rest->model, model) == 0) {
            return rest->until;
        }
    }
    return 0;
}

char *model_rest_lane(const char *model, int is_refused) {
    return text_joined(is_refused ? REFUSED_LANE : "", model, NULL);
}

void model_rests_free_entries(spisor_entry *entries, size_t count) {
    for (size_t index = 0; entries != NULL && index < count; index++) {
        spisor_memory_release((char *)entries[index].key);
    }
    spisor_memory_release(entries);
}

int model_rests_value(const model_rests *rests, spisor_entry **entries, spisor_value *value) {
    const spisor_value empty = {SPISOR_VALUE_RECORD, 0, 0, NULL, 0, NULL, NULL, 0};
    *entries = spisor_memory_allocate_zeroed(rests->count + 1, sizeof **entries);
    *value = empty;
    if (*entries == NULL) {
        return 0;
    }
    value->entries = *entries;
    for (; value->count < rests->count; value->count++) {
        const model_rest *rest = &rests->items[value->count];
        const spisor_value until = {SPISOR_VALUE_NUMBER, 0, rest->until, NULL, 0, NULL, NULL, 0};
        char *lane = model_rest_lane(rest->model, rest->is_refused);
        if (lane == NULL) {
            return 0;
        }
        const spisor_entry entry = {lane, strlen(lane), until};
        (*entries)[value->count] = entry;
    }
    return 1;
}
