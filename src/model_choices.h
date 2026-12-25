#ifndef CUSTOM_CONNECTOR_MODEL_CHOICES_H
#define CUSTOM_CONNECTOR_MODEL_CHOICES_H

/** @file The choices a user picks models from, each `{"value", "label", "said"?, "marked"?}`, found by the model's id. */

#include <stddef.h>

#include "cJSON.h"

/** More than any service has, and few enough that no list keeps its user waiting. */
#define MODEL_CHOICES_MOST 5000
#define MODEL_ID_MOST 256

typedef struct model_choices {
    /** Taken by the answer it is put into. */
    cJSON *list;
    size_t count;
    /** Whether it holds only a part of the service's list, which was longer than it takes or was not read to its end. */
    int is_cut;
    /** The choices by the hash of their id, at most a third of the places taken. */
    cJSON **places;
} model_choices;

/** 0 out of memory, `choices` then to be freed all the same. */
int model_choices_open(model_choices *choices);

/** Frees what no answer took. */
void model_choices_free(model_choices *choices);

/** The choice of the model `id`, NULL when there is none. */
cJSON *model_choice_of(const model_choices *choices, const char *id);

/** Adds the model, `value` moved into it, `said` NULL for nothing beside its id; 0 out of memory. There is none of its id. */
int model_choices_add(model_choices *choices, cJSON *value, const char *id, const char *said);

#endif
