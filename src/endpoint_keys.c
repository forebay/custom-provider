#include "endpoint_keys.h"

#include <string.h>

#include "spisor/allocation.h"
#include "spisor/definition.h"
#include "text.h"

/** Answers a secrets operation's status, its refusal moved into `refusal` as the plugin's own. */
static spisor_status answered(const weivel_standard_secrets *secrets, weivel_status status,
                              weivel_standard_service_refusal *given, spisor_refusal *refusal) {
    spisor_status answer = SPISOR_OK;
    if (status == WEIVEL_STATUS_NONE) {
        answer = SPISOR_NONE;
    } else if (status == WEIVEL_STATUS_OUT_OF_MEMORY) {
        answer = SPISOR_OUT_OF_MEMORY;
    } else if (status != WEIVEL_STATUS_OK) {
        answer = spisor_refuse(refusal, given->detail, given->fix);
    }
    secrets->release_refusal(secrets->context, given);
    return answer;
}

static char *secret_name(const char *id) {
    return text_joined("endpoint.", id, ".key", NULL);
}

/** The secret's bytes as a text, NULL out of memory. */
static char *text_of(const weivel_standard_secret *secret) {
    char *text = spisor_memory_allocate(secret->length + 1);
    if (text != NULL) {
        if (secret->length > 0) {
            memcpy(text, secret->bytes, secret->length);
        }
        text[secret->length] = '\0';
    }
    return text;
}

spisor_status endpoint_key_read(const weivel_standard_secrets *secrets, const char *id, char **key,
                                spisor_refusal *refusal) {
    char *name = secret_name(id);
    if (name == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    weivel_standard_secret secret = WEIVEL_INIT(weivel_standard_secret);
    weivel_standard_service_refusal given = WEIVEL_INIT(weivel_standard_service_refusal);
    weivel_status read = secrets->get(secrets->context, name, &secret, &given);
    spisor_status status = answered(secrets, read, &given, refusal);
    if (status == SPISOR_OK) {
        *key = text_of(&secret);
        status = *key == NULL ? SPISOR_OUT_OF_MEMORY : SPISOR_OK;
    }
    secrets->release_secret(secrets->context, &secret);
    spisor_memory_release(name);
    return status;
}

void endpoint_key_release(char *key) {
    if (key != NULL) {
        spisor_overwrite(key, strlen(key));
        spisor_memory_release(key);
    }
}

spisor_status endpoint_key_store(const weivel_standard_secrets *secrets, const char *id, const char *key,
                                 spisor_refusal *refusal) {
    if (!text_is_visible(key)) {
        return spisor_refuse(refusal, "the key is empty or holds a character other than visible ASCII",
                             "pass the key alone, with no spaces, quotes or line breaks around it");
    }
    char *name = secret_name(id);
    if (name == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    weivel_standard_service_refusal given = WEIVEL_INIT(weivel_standard_service_refusal);
    weivel_status stored = secrets->set(secrets->context, name, (const uint8_t *)key, strlen(key), &given);
    spisor_memory_release(name);
    return answered(secrets, stored, &given, refusal);
}

spisor_status endpoint_key_remove(const weivel_standard_secrets *secrets, const char *id, spisor_refusal *refusal) {
    char *name = secret_name(id);
    if (name == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    weivel_standard_service_refusal given = WEIVEL_INIT(weivel_standard_service_refusal);
    weivel_status removed = secrets->remove(secrets->context, name, &given);
    spisor_memory_release(name);
    return answered(secrets, removed, &given, refusal);
}
