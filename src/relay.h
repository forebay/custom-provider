#ifndef CUSTOM_CONNECTOR_RELAY_H
#define CUSTOM_CONNECTOR_RELAY_H

#include "spisor/status.h"

/** A service's release for the refusals it fills, which its own allocator made. */
typedef void (*refusal_release)(void *context, spisor_refusal *refusal);

/**
 * Answers `status`, a refusal a service filled moved into `refusal` as this plugin's own, freed with
 * spisor_refusal_release, and the service's released; OUT_OF_MEMORY when it could not be moved.
 */
spisor_status relay_refusal(spisor_status status, spisor_refusal *given, refusal_release release, void *context,
                            spisor_refusal *refusal);

#endif
