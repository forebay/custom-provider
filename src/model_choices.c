#include "model_choices.h"

#include <stdint.h>
#include <string.h>

#include "spisor/allocation.h"

#define PLACES 16384u

static uint32_t hash_of(const char *id) {
    uint32_t hash = 2166136261u;
    for (; *id != '\0'; id++) {
        hash = (hash ^ (unsigned char)*id) * 16777619u;
    }
    return hash;
}

static const char *id_of(const cJSON *choice) {
    return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(choice, "label"));
}

/** The place of the model `id`, a free one when it has none. */
static size_t place_of(const model_choices *choices, const char *id) {
    size_t place = hash_of(id) % PLACES;
    while (choices->places[place] != NULL && strcmp(id_of(choices->places[place]), id) != 0) {
        place = (place + 1) % PLACES;
    }
    return place;
}

int model_choices_open(model_choices *choices) {
    memset(choices, 0, sizeof *choices);
    choices->list = cJSON_CreateArray();
    choices->places = spisor_memory_allocate_zeroed(PLACES, sizeof *choices->places);
    return choices->list != NULL && choices->places != NULL;
}

void model_choices_free(model_choices *choices) {
    cJSON_Delete(choices->list);
    spisor_memory_release(choices->places);
    memset(choices, 0, sizeof *choices);
}

cJSON *model_choice_of(const model_choices *choices, const char *id) {
    return choices->places[place_of(choices, id)];
}

int model_choices_add(model_choices *choices, cJSON *value, const char *id, const char *said) {
    cJSON *choice = cJSON_CreateObject();
    if (choice == NULL || !cJSON_AddItemToObject(choice, "value", value)) {
        cJSON_Delete(value);
        cJSON_Delete(choice);
        return 0;
    }
    int whole = cJSON_AddStringToObject(choice, "label", id) != NULL &&
                (said == NULL || cJSON_AddStringToObject(choice, "said", said) != NULL);
    if (!whole || !cJSON_AddItemToArray(choices->list, choice)) {
        cJSON_Delete(choice);
        return 0;
    }
    choices->places[place_of(choices, id)] = choice;
    choices->count++;
    return 1;
}
