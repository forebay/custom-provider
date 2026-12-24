#ifndef CUSTOM_PROVIDER_ENDPOINT_PAUSE_H
#define CUSTOM_PROVIDER_ENDPOINT_PAUSE_H

/**
 * @file
 * Which endpoints the user paused, in `<accounts folder>/paused.json`, apart from their accounts, so an account that is added,
 * changed or removed leaves a pause as it is.
 */

#include "account_store.h"

/** Whether the endpoint `id` is paused, into `*paused`; OK, REFUSED or OUT_OF_MEMORY. */
spisor_status endpoint_pause_read(const endpoint_accounts *accounts, const char *id, int *paused, spisor_refusal *refusal);

/** Pauses the endpoint `id` or resumes it. */
spisor_status endpoint_pause_set(const endpoint_accounts *accounts, const char *id, int paused, spisor_refusal *refusal);

#endif
