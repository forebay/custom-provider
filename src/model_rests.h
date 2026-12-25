#ifndef CUSTOM_CONNECTOR_MODEL_RESTS_H
#define CUSTOM_CONNECTOR_MODEL_RESTS_H

#include <stddef.h>

#include "spisor/value.h"

/**
 * @file
 * For which of a provider's models an account rests, and until when. Vendors count their limits by model, free plans above
 * all, so a limit rests an account for the model asked alone. A model the vendor refused the account is asked on it last.
 */

typedef struct model_rest {
    /** The model's name at the provider. */
    char *model;
    double until;
    /** Whether the vendor refused the model rather than limited it. */
    int is_refused;
} model_rest;

typedef struct model_rests {
    model_rest *items;
    size_t count;
} model_rests;

/** The account's member they are kept in, the accounts service's own, which claims by it. */
#define MODEL_RESTS_MEMBER "rateLimitResetTimes"

/**
 * Reads those of the account's record that still run at `now`, on a clock that went back by `went_back`, 0 for one that did
 * not; 0 out of memory. Freed with model_rests_free, also then.
 */
int model_rests_read(const spisor_value *record, double now, double went_back, model_rests *rests);

void model_rests_free(model_rests *rests);

/** When the model's limit, or its refusal, ends; 0 for one that does not run. */
double model_rests_until(const model_rests *rests, const char *model, int is_refused);

/** The name the accounts service is given for it, freed by the caller; NULL out of memory. */
char *model_rest_lane(const char *model, int is_refused);

/** They as the record's member, `*entries` holding its names and to be freed with model_rests_free_entries; 0 out of memory. */
int model_rests_value(const model_rests *rests, spisor_entry **entries, spisor_value *value);

void model_rests_free_entries(spisor_entry *entries, size_t count);

#endif
