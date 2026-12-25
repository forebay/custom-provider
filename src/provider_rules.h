#ifndef CUSTOM_CONNECTOR_PROVIDER_RULES_H
#define CUSTOM_CONNECTOR_PROVIDER_RULES_H

#include "provider_list.h"

/** Which configured provider serves a request and as which upstream model, or the `problem` why none does. */
typedef struct provider_resolution {
    const provider *provider;
    /** The part of the request's model after its first slash. */
    const char *model;
    char *problem;
    /** Whether the problem is that no provider of the model's id is served, as when the user removed it. */
    int is_gone;
} provider_resolution;

/**
 * Why the provider at `index` cannot be served, checked against the ones before it, into `*problem`, NULL when it can.
 *
 * @return 0 out of memory.
 * @implNote Ids are compared ignoring case, since each names an accounts file and a secret, and Windows and macOS
 * keep neither apart by case.
 */
int provider_check(const provider_list *list, size_t index, char **problem);

/** Whether `id`, NULL for none, may name a provider, so that it holds nothing but the characters of a name. */
int provider_has_valid_id(const char *id);

/** Whether the provider could be served if it had a model. */
int provider_lacks_models_alone(const provider *item);

/** What the user should know of a provider that is served, `http`'s own text, NULL when there is nothing. */
const char *provider_warning(const provider *item);

/** Why an upstream cannot be asked for `model` on the provider, a static text, NULL when it can. */
const char *provider_model_problem(const provider *served, const char *model);

/** The most tokens `model` is stated to write, the provider's own for a model it does not list, 0 when none is. */
uint64_t provider_most_output(const provider *served, const char *model);

/** Whether `model` takes `temperature` and `top_p` though it may think, the provider's word for a model it does not list. */
int provider_takes_sampling(const provider *served, const char *model);

/** The efforts `model` takes, the provider's own for a model it does not list. */
effort_list provider_efforts(const provider *served, const char *model);

/**
 * Takes `model`, `<providerId>/<model>`, apart and finds its provider.
 *
 * @return 0 out of memory; else 1, with `problem`, freed by the caller, set when `provider` is NULL.
 */
int provider_resolve(const provider_list *list, const char *model, provider_resolution *resolution);

/** Whether the provider is asked in the older dialect. */
int provider_is_older(const provider *item);

/** The first provider with exactly that id, usable or not, NULL when none has it. */
const provider *provider_named(const provider_list *list, const char *id);

#endif
