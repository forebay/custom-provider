#include "account_words.h"

#include <math.h>
#include <stdio.h>

#include "spisor/allocation.h"
#include "text.h"

#define NUMBER_BYTES 64
#define MILLISECONDS_PER_MINUTE 60000.0
#define MINUTES_PER_HOUR 60

double account_limited_until(const provider_account *account, const provider *item) {
    double first = 0;
    if (account->is_limited) {
        return account->resting_until;
    }
    for (size_t index = 0; index < item->model_count; index++) {
        double until = item->models[index].id == NULL ? 0 : model_rests_until(&account->models, item->models[index].id, 0);
        if (until == 0) {
            return 0;
        }
        first = first == 0 ? until : fmin(first, until);
    }
    return first;
}

/** @implNote The wait and not the time of day, which the plugin does not know as the user's clock shows it. */
char *account_wait_told(double milliseconds) {
    char told[NUMBER_BYTES];
    long minutes = (long)ceil(milliseconds / MILLISECONDS_PER_MINUTE);
    if (minutes < MINUTES_PER_HOUR) {
        snprintf(told, sizeof told, "%ld min", minutes);
    } else {
        snprintf(told, sizeof told, "%ld h %ld min", minutes / MINUTES_PER_HOUR, minutes % MINUTES_PER_HOUR);
    }
    return spisor_memory_duplicate_text(told);
}

/** Of the models the account rests for in one way, how many there are and the one that ends first. */
static size_t first_to_end(const model_rests *rests, int is_refused, const model_rest **first) {
    size_t count = 0;
    *first = NULL;
    for (size_t index = 0; index < rests->count; index++) {
        const model_rest *rest = &rests->items[index];
        if (rest->is_refused == is_refused) {
            *first = *first == NULL || rest->until < (*first)->until ? rest : *first;
            count++;
        }
    }
    return count;
}

static char *models_counted(size_t count) {
    char told[NUMBER_BYTES];
    snprintf(told, sizeof told, "%lu models", (unsigned long)count);
    return spisor_memory_duplicate_text(told);
}

char *account_model_limits_told(const provider_account *account, double now) {
    const model_rest *first = NULL;
    size_t count = first_to_end(&account->models, 0, &first);
    if (count == 0) {
        return spisor_memory_duplicate_text("");
    }
    char *wait = account_wait_told(first->until - now);
    char *models = count == 1 ? spisor_memory_duplicate_text(first->model) : models_counted(count);
    char *told = wait == NULL || models == NULL
                     ? NULL
                     : text_joined("limited for ", models, count == 1 ? " for " : ", the first for ", wait, NULL);
    spisor_memory_release(models);
    spisor_memory_release(wait);
    return told;
}

char *account_refused_models_told(const provider_account *account) {
    const model_rest *first = NULL;
    size_t count = first_to_end(&account->models, 1, &first);
    return count > 1 ? models_counted(count) : spisor_memory_duplicate_text(count == 0 ? "" : first->model);
}
