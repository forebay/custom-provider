#ifndef CUSTOM_CONNECTOR_PROVIDER_PAUSE_H
#define CUSTOM_CONNECTOR_PROVIDER_PAUSE_H

/**
 * @file
 * Which providers the user paused, in `<accounts folder>/paused.json`, apart from their accounts, so an account that is added,
 * changed or removed leaves a pause as it is.
 */

#include "account_store.h"

/** Whether the provider `id` is paused, into `*paused`; OK, REFUSED or OUT_OF_MEMORY. */
spisor_status provider_pause_read(const provider_accounts *accounts, const char *id, int *paused, spisor_refusal *refusal);

/** Pauses the provider `id` or resumes it. */
spisor_status provider_pause_set(const provider_accounts *accounts, const char *id, int paused, spisor_refusal *refusal);

#endif
