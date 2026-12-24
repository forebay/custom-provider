#ifndef CUSTOM_PROVIDER_ENDPOINT_RULES_H
#define CUSTOM_PROVIDER_ENDPOINT_RULES_H

#include "endpoint_list.h"

/** Which configured endpoint serves a request and as which upstream model, or the `problem` why none does. */
typedef struct endpoint_resolution {
    const endpoint *endpoint;
    /** The part of the request's model after its first slash. */
    const char *model;
    char *problem;
    /** Whether the problem is that no endpoint of the model's id is served, as when the user removed it. */
    int is_gone;
} endpoint_resolution;

/**
 * Why the endpoint at `index` cannot be served, checked against the ones before it, into `*problem`, NULL when it can.
 *
 * @return 0 out of memory.
 * @implNote Ids are compared ignoring case, since each names an accounts file and a secret, and Windows and macOS
 * keep neither apart by case.
 */
int endpoint_check(const endpoint_list *list, size_t index, char **problem);

/** Whether `id`, NULL for none, may name an endpoint, so that it holds nothing but the characters of a name. */
int endpoint_has_valid_id(const char *id);

/** Whether the endpoint could be served if it had a model. */
int endpoint_lacks_models_alone(const endpoint *item);

/** What the user should know of an endpoint that is served, `http`'s own text, NULL when there is nothing. */
const char *endpoint_warning(const endpoint *item);

/** Why an upstream cannot be asked for `model` on the endpoint, a static text, NULL when it can. */
const char *endpoint_model_problem(const endpoint *served, const char *model);

/** The most tokens `model` is stated to write, the endpoint's own for a model it does not list, 0 when none is. */
uint64_t endpoint_most_output(const endpoint *served, const char *model);

/** Whether `model` takes `temperature` and `top_p` though it may think, the endpoint's word for a model it does not list. */
int endpoint_takes_sampling(const endpoint *served, const char *model);

/** The efforts `model` takes, the endpoint's own for a model it does not list. */
effort_list endpoint_efforts(const endpoint *served, const char *model);

/**
 * Takes `model`, `<endpointId>/<model>`, apart and finds its endpoint.
 *
 * @return 0 out of memory; else 1, with `problem`, freed by the caller, set when `endpoint` is NULL.
 */
int endpoint_resolve(const endpoint_list *list, const char *model, endpoint_resolution *resolution);

/** Whether the endpoint is asked in the older dialect. */
int endpoint_is_older(const endpoint *item);

/** The first endpoint with exactly that id, usable or not, NULL when none has it. */
const endpoint *endpoint_named(const endpoint_list *list, const char *id);

#endif
