#ifndef CUSTOM_CONNECTOR_LISTED_MODELS_H
#define CUSTOM_CONNECTOR_LISTED_MODELS_H

/** @file The models a service lists itself, as the choices a user picks from. */

#include "provider_list.h"
#include "model_choices.h"

/** Until when a list is read, by the clock `now`. */
typedef struct reading_time {
    double (*now)(void);
    double until;
} reading_time;
#include "service_list.h"

/**
 * Adds a choice, as far as `choices` takes them, for each model `answer` lists that a request can name and it has not, read as `listed_at` says, an
 * entry's `modelsAt`, or as the provider's format has it for NULL. A model the service's entry holds is its id alone, so
 * that a later entry can correct its sizes; any other is a record with the sizes and efforts the answer has for it.
 *
 * @param added set to how many were added.
 * @return 0 out of memory.
 */
int listed_models_add(const provider *item, const spisor_value *service, const spisor_value *listed_at,
                      const spisor_value *answer, const reading_time *time, model_choices *choices, size_t *added);

/** Adds a choice for each model the entry holds that `choices` has not, those it marks first; 0 out of memory. */
int known_models_add(const spisor_value *service, model_choices *choices);

/** Marks the choices the entry marks and puts them first; 0 out of memory. */
int known_models_mark(const spisor_value *service, model_choices *choices);

#endif
