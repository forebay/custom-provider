#ifndef CUSTOM_PROVIDER_PLUGIN_KEYS_H
#define CUSTOM_PROVIDER_PLUGIN_KEYS_H

#include <weivel/c/context/operations.h>

#include "provider.h"

#define PLUGIN_KEYS_COUNT 3

/**
 * The service `custom-provider:keys`, whose methods the manifest's actions call. `set` stores the text `key` for the
 * usable endpoint the text `endpoint` names and forgets its cooldown; `remove` drops an endpoint's key, configured or
 * not, so a key left by a deleted endpoint can go too; both answer `{"endpoint": <id>, "hasKey": <whether>}`. `list`
 * answers `{"endpoints": [...]}`, each with `id`, `hasKey` and, when it is skipped, the `problem`, else its `label`,
 * `baseUrl`, `format` and `models`, a model with a size as `{id, context, output}` and any other as its id. `set` and
 * `list` add a `warning` of an endpoint whose key and prompts others in the network can read. No answer and no reason
 * holds a key. Each fails once the provider was ended.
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
