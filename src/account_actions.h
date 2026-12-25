#ifndef CUSTOM_CONNECTOR_ACCOUNT_ACTIONS_H
#define CUSTOM_CONNECTOR_ACCOUNT_ACTIONS_H

/**
 * @file
 * What the user does to a provider's accounts. Each answers OK with the empty `answer` filled, REFUSED with what to repair, or
 * OUT_OF_MEMORY. No answer and no refusal holds a key.
 *
 * An action on one of several accounts that names none answers `{"ask": {"input": "account", "say": <which there are>}}` and
 * changes nothing, on which an interface asks and runs it again.
 */

#include "cJSON.h"
#include "connector.h"

/** What the user gave, NULL for what they left out: `account` by its number or its name, `name` the one a new account gets. */
typedef struct account_request {
    const char *provider;
    const char *account;
    const char *name;
    const char *key;
    /** The address of a provider added just now, so its first account is meant and nothing is kept of a refusal; else NULL. */
    const char *base_url;
    /** Whether the user agreed to what the service's terms say of several accounts. */
    int is_agreed;
} account_request;

/**
 * Whether the provider found under the name still has the address the user gave the key for: OK, also when they gave none, or
 * REFUSED.
 *
 * @implNote Two windows may add one name with different addresses, and a key belongs to the one it was typed beside.
 */
spisor_status account_check_address(const account_request *request, const provider *found, spisor_refusal *refusal);

/**
 * Stores the key as the account's and forgets its cooldown; `{"provider", "hasKey", "warning"?}`, and for a provider added
 * just now `said`, when it replaces one kept from before or nobody told whether it is right, or the question account_terms_ask
 * asks first.
 */
spisor_status account_set_key(const custom_connector *connector, const account_request *request, cJSON *answer,
                              spisor_refusal *refusal);

/**
 * Adds an account behind the others; `{"provider", "account", "hasKey", "warning"?}`. A second one at a service whose terms
 * speak against it is asked about first: `{"ask": {"input": "agree", "say": <what they say>}}`.
 */
spisor_status account_add(const custom_connector *connector, const account_request *request, cJSON *answer,
                          spisor_refusal *refusal);

/** Deletes the account and its key; `{"provider", "hasKey"}`, whether a key of another is left. */
spisor_status account_remove(const custom_connector *connector, const account_request *request, cJSON *answer,
                             spisor_refusal *refusal);

/** Has the account asked before the provider's others; `{"provider"}`. */
spisor_status account_put_first(const custom_connector *connector, const account_request *request, cJSON *answer,
                                spisor_refusal *refusal);

/** Deletes every account and key of the provider, configured or not; `{"provider", "hasKey": false}`. */
spisor_status account_remove_all(const custom_connector *connector, const char *provider, cJSON *answer,
                                 spisor_refusal *refusal);

/** Forgets every limit and refusal the provider's accounts rest for; configured or not. */
spisor_status account_try_again(const custom_connector *connector, const char *provider, spisor_refusal *refusal);

#endif
