#ifndef CUSTOM_PROVIDER_ACCOUNT_ACTIONS_H
#define CUSTOM_PROVIDER_ACCOUNT_ACTIONS_H

/**
 * @file
 * What the user does to an endpoint's accounts. Each answers OK with the empty `answer` filled, REFUSED with what to repair, or
 * OUT_OF_MEMORY. No answer and no refusal holds a key.
 *
 * An action on one of several accounts that names none answers `{"ask": {"input": "account", "say": <which there are>}}` and
 * changes nothing, on which an interface asks and runs it again.
 */

#include "cJSON.h"
#include "provider.h"

/** What the user gave, NULL for what they left out: `account` by its number or its name, `name` the one a new account gets. */
typedef struct account_request {
    const char *endpoint;
    const char *account;
    const char *name;
    const char *key;
    /** The address of an endpoint added just now, so its first account is meant and nothing is kept of a refusal; else NULL. */
    const char *base_url;
    /** Whether the user agreed to what the service's terms say of several accounts. */
    int is_agreed;
} account_request;

/**
 * Whether the endpoint found under the name still has the address the user gave the key for: OK, also when they gave none, or
 * REFUSED.
 *
 * @implNote Two windows may add one name with different addresses, and a key belongs to the one it was typed beside.
 */
spisor_status account_check_address(const account_request *request, const endpoint *found, spisor_refusal *refusal);

/**
 * Stores the key as the account's and forgets its cooldown; `{"endpoint", "hasKey", "warning"?}`, and for an endpoint added
 * just now `said`, when it replaces one kept from before or nobody told whether it is right, or the question account_terms_ask
 * asks first.
 */
spisor_status account_set_key(const custom_provider *provider, const account_request *request, cJSON *answer,
                              spisor_refusal *refusal);

/**
 * Adds an account behind the others; `{"endpoint", "account", "hasKey", "warning"?}`. A second one at a service whose terms
 * speak against it is asked about first: `{"ask": {"input": "agree", "say": <what they say>}}`.
 */
spisor_status account_add(const custom_provider *provider, const account_request *request, cJSON *answer,
                          spisor_refusal *refusal);

/** Deletes the account and its key; `{"endpoint", "hasKey"}`, whether a key of another is left. */
spisor_status account_remove(const custom_provider *provider, const account_request *request, cJSON *answer,
                             spisor_refusal *refusal);

/** Has the account asked before the endpoint's others; `{"endpoint"}`. */
spisor_status account_put_first(const custom_provider *provider, const account_request *request, cJSON *answer,
                                spisor_refusal *refusal);

/** Deletes every account and key of the endpoint, configured or not; `{"endpoint", "hasKey": false}`. */
spisor_status account_remove_all(const custom_provider *provider, const char *endpoint, cJSON *answer,
                                 spisor_refusal *refusal);

/** Forgets every limit and refusal the endpoint's accounts rest for; configured or not. */
spisor_status account_try_again(const custom_provider *provider, const char *endpoint, spisor_refusal *refusal);

#endif
