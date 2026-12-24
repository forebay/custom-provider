#ifndef CUSTOM_PROVIDER_ENDPOINT_ITEMS_H
#define CUSTOM_PROVIDER_ENDPOINT_ITEMS_H

#include "cJSON.h"
#include "provider.h"

/**
 * Fills the empty `answer` as an interface reads a plugin's items: `{"provider", "items", "models", "problems"?}`, an
 * item for each endpoint and one, `unused`, for each key no endpoint has.
 *
 * An endpoint's item has its `state`, what is `said` of it, never more than is known, a limit's end as `until`, what to
 * do as `fix`, and unless it is skipped its `baseUrl`, `format`, `models` and any `warning`. `models` lists what
 * `forebay.connector` serves, and `problems` the numbers a default stands in for. No key is in any of it.
 *
 * @return OK; REFUSED when the settings, the secrets or the accounts cannot be read; OUT_OF_MEMORY.
 */
spisor_status endpoint_items_list(const provider_hooks *hooks, cJSON *answer, spisor_refusal *refusal);

#endif
