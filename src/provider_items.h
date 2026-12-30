#ifndef CUSTOM_CONNECTOR_PROVIDER_ITEMS_H
#define CUSTOM_CONNECTOR_PROVIDER_ITEMS_H

#include "cJSON.h"
#include "connector.h"

/**
 * Fills the empty `answer` as an interface reads a plugin's items: `{"connector", "items", "models", "problems"?}`, an
 * item for each provider and one, `unused`, for each key no provider has.
 *
 * A provider's item has its `state`, what is `said` of it, never more than is known, a limit's end as `until`, what to
 * do as `fix`, whether there is a key as `credential`, each of several `accounts`, and unless it is skipped its `baseUrl`,
 * `format`, `models` and any `warning`. `models` lists what `forebay.connector` serves, with the `context` the setting names, and
 * `problems` the numbers a default stands in for and that a kept key could not be read. No key is in any of it.
 *
 * A provider whose keys cannot be read is listed with the reason, `problem` unless it is paused, without `credential` and
 * `accounts`.
 *
 * @return OK; REFUSED when the settings or which providers are paused cannot be read; OUT_OF_MEMORY.
 */
spisor_status provider_items_list(const connector_hooks *hooks, cJSON *answer, spisor_refusal *refusal);

#endif
