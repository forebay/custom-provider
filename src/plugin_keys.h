#ifndef CUSTOM_PROVIDER_PLUGIN_KEYS_H
#define CUSTOM_PROVIDER_PLUGIN_KEYS_H

#include <weivel/c/context/operations.h>

#include "provider.h"

#define PLUGIN_KEYS_COUNT 10

/**
 * The service `custom-provider:keys`, whose methods the manifest's actions call. Each takes the text `endpoint`, but `list`,
 * which answers what endpoint_items_list does. `set`, `add`, `removeOne` and `putFirst` are the actions of
 * account_actions.h on one of the endpoint's accounts; `set` with a `baseUrl` is for an endpoint added just now, and
 * without `models` answers model_question_ask's question and saves nothing. `remove`
 * deletes every key of an endpoint, configured or not, so those a deleted endpoint left can go too. `pause` and `resume`
 * take a configured endpoint, and `forget` one that left the settings, whose pause and cooldowns go while its keys stay;
 * `tryAgain` forgets what its accounts rest for;
 * each answers `{"endpoint": <id>}`. No answer and no reason holds a key. Each fails once the provider was ended.
 */
typedef struct plugin_keys {
    weivel_c_operation operations[PLUGIN_KEYS_COUNT];
    const weivel_c_operation *listed[PLUGIN_KEYS_COUNT];
    weivel_c_methods methods;
    const custom_provider *provider;
} plugin_keys;

/** Fills `keys` over `provider`, which must outlive it, ready to register as methods. */
void plugin_keys_describe(plugin_keys *keys, const custom_provider *provider);

#endif
