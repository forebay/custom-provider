#ifndef CUSTOM_CONNECTOR_ACCOUNT_TERMS_H
#define CUSTOM_CONNECTOR_ACCOUNT_TERMS_H

#include "cJSON.h"
#include "connector.h"

/**
 * Asks before one more key is added at a service whose terms speak against several accounts of one person:
 * `{"ask": {"input": "agree", "say": <what they say>}}` in `answer`, with `*asks` set. The service is known by the address, so
 * neither another short name nor an address typed by hand passes it by. Nothing is asked while no key for the address is kept.
 *
 * @param providers the ones there are, among which `item` may be.
 */
spisor_status account_terms_ask(const custom_connector *connector, const provider_list *providers, const provider *item,
                                cJSON *answer, int *asks, spisor_refusal *refusal);

#endif
