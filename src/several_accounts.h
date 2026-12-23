#ifndef CUSTOM_PROVIDER_SEVERAL_ACCOUNTS_H
#define CUSTOM_PROVIDER_SEVERAL_ACCOUNTS_H

#include "cJSON.h"
#include "keyed_accounts.h"

/**
 * Says of an endpoint with several accounts how each stands, which one is asked next and that a limited one is asked again
 * once its limit ends, with `warning` behind it, NULL for none. The item is `ready` while one can answer, else `limited`
 * `until` the first limit ends, else a `problem`. OK or OUT_OF_MEMORY.
 */
spisor_status several_accounts_say(const keyed_accounts *accounts, const char *warning, double now, cJSON *shown);

#endif
