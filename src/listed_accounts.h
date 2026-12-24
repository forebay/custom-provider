#ifndef CUSTOM_PROVIDER_LISTED_ACCOUNTS_H
#define CUSTOM_PROVIDER_LISTED_ACCOUNTS_H

#include "provider.h"

/**
 * Fills the empty answer with the accounts of the model's endpoint that have a key, in the user's order: none for a model no
 * endpoint serves and for a paused endpoint. OK; REFUSED when the settings, the secrets or the accounts cannot be read;
 * OUT_OF_MEMORY.
 */
spisor_status listed_accounts_fill(const provider_hooks *hooks, const char *model, forebay_connector_accounts_answer *answer,
                                   spisor_refusal *refusal);

/** Frees what listed_accounts_fill put in the answer and leaves it empty. */
void listed_accounts_release(forebay_connector_accounts_answer *answer);

#endif
