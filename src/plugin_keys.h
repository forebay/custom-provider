#ifndef CUSTOM_CONNECTOR_PLUGIN_KEYS_H
#define CUSTOM_CONNECTOR_PLUGIN_KEYS_H

#include <weivel/c/context/operations.h>

#include "connector.h"

#define PLUGIN_KEYS_COUNT 10

/**
 * The service `custom-connector:keys`, whose methods the manifest's actions call. Each takes the text `provider`, but `list`,
 * which answers what provider_items_list does. `set`, `add`, `removeOne` and `putFirst` are the actions of
 * account_actions.h on one of the provider's accounts; `set` with a `baseUrl` is for a provider added just now, and
 * without `models` answers model_question_ask's question and saves nothing. `remove`
 * deletes every key of a provider, configured or not, so those a deleted provider left can go too. `pause` and `resume`
 * take a configured provider, and `forget` one that left the settings, whose pause and cooldowns go while its keys stay;
 * `tryAgain` forgets what its accounts rest for;
 * each answers `{"provider": <id>}`. No answer and no reason holds a key. Each fails once the connector was ended.
 */
typedef struct plugin_keys {
    weivel_c_operation operations[PLUGIN_KEYS_COUNT];
    const weivel_c_operation *listed[PLUGIN_KEYS_COUNT];
    weivel_c_methods methods;
    const custom_connector *connector;
} plugin_keys;

/** Fills `keys` over `connector`, which must outlive it, ready to register as methods. */
void plugin_keys_describe(plugin_keys *keys, const custom_connector *connector);

#endif
