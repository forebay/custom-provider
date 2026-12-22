#ifndef CUSTOM_PROVIDER_ENDPOINT_KEYS_H
#define CUSTOM_PROVIDER_ENDPOINT_KEYS_H

#include "spisor/status.h"
#include "weivel/services.h"

/**
 * The key of the endpoint `id`, kept in the host's secrets as `endpoint.<id>.key`, into `*key`, freed with
 * endpoint_key_release. OK; NONE when it has none; REFUSED when the secrets cannot be read; OUT_OF_MEMORY.
 */
spisor_status endpoint_key_read(const weivel_standard_secrets *secrets, const char *id, char **key,
                                spisor_refusal *refusal);

/** Overwrites the key's bytes and frees it. NULL does nothing. */
void endpoint_key_release(char *key);

/** OK; REFUSED for a key no header can carry, never naming it, or when the secrets cannot be written; OUT_OF_MEMORY. */
spisor_status endpoint_key_store(const weivel_standard_secrets *secrets, const char *id, const char *key,
                                 spisor_refusal *refusal);

/** OK, also when it has none; REFUSED when the secrets cannot be written; OUT_OF_MEMORY. */
spisor_status endpoint_key_remove(const weivel_standard_secrets *secrets, const char *id, spisor_refusal *refusal);

#endif
