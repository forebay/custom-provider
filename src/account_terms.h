#ifndef CUSTOM_PROVIDER_ACCOUNT_TERMS_H
#define CUSTOM_PROVIDER_ACCOUNT_TERMS_H

#include "cJSON.h"
#include "provider.h"

/**
 * Asks before one more key is added at a service whose terms speak against several accounts of one person:
 * `{"ask": {"input": "agree", "say": <what they say>}}` in `answer`, with `*asks` set. The service is known by the address, so
 * neither another short name nor an address typed by hand passes it by. Nothing is asked while no key for the address is kept.
 *
 * @param endpoints the ones there are, among which `item` may be.
 */
spisor_status account_terms_ask(const custom_provider *provider, const endpoint_list *endpoints, const endpoint *item,
                                cJSON *answer, int *asks, spisor_refusal *refusal);

#endif
