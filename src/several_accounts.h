#ifndef CUSTOM_CONNECTOR_SEVERAL_ACCOUNTS_H
#define CUSTOM_CONNECTOR_SEVERAL_ACCOUNTS_H

#include "cJSON.h"
#include "keyed_accounts.h"

/**
 * Says of a provider with several accounts how each stands, which one is asked next, which one was asked last and that a limited
 * one is asked again once its limit ends, with the provider's warning behind it. The item is `ready` while one can answer, else `limited`
 * `until` the first limit ends, else a `problem`. OK or OUT_OF_MEMORY.
 */
spisor_status several_accounts_say(const keyed_accounts *accounts, const provider *item, double now, cJSON *shown);

#endif
