#include "endpoint_keys.h"

#include <string.h>

#include "endpoint_origin.h"
#include "spisor/allocation.h"
#include "spisor/definition.h"
#include "text.h"

/** Between a stored key and its origin; neither holds a space. */
#define ORIGIN_END ' '
#define ORIGIN_END_TEXT " "
/** Sent to a server that checks none, whose clients must name one all the same. */
#define NO_KEY "none"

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

/** @implNote An account's id holds no dot, so no endpoint and account share their secret's name with another two. */
static char *secret_name(const char *id, const char *account) {
    return text_joined("endpoint.", id, ".key.", account, NULL);
}

/** The key in a stored secret, `<origin> <key>`, NULL when it is for another origin. */
static const uint8_t *key_in(const weivel_standard_secret *secret, const char *origin) {
    size_t length = strlen(origin);
    int is_for_origin = secret->length > length && memcmp(secret->bytes, origin, length) == 0 &&
                        secret->bytes[length] == ORIGIN_END;
    return is_for_origin ? secret->bytes + length + 1 : NULL;
}

/** A copy of the key in the secret; NONE when it holds none for the origin. */
static spisor_status copy_key(const weivel_standard_secret *secret, const char *origin, char **key) {
    const uint8_t *stored = key_in(secret, origin);
    if (stored == NULL) {
        return SPISOR_NONE;
    }
    size_t length = secret->length - (size_t)(stored - secret->bytes);
    *key = spisor_memory_allocate(length + 1);
    if (*key == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    memcpy(*key, stored, length);
    (*key)[length] = '\0';
    return SPISOR_OK;
}

static spisor_status read_for_origin(const weivel_standard_secrets *secrets, const char *name, const char *origin,
                                     char **key, spisor_refusal *refusal) {
    weivel_standard_secret secret = WEIVEL_INIT(weivel_standard_secret);
    weivel_standard_service_refusal given = WEIVEL_INIT(weivel_standard_service_refusal);
    weivel_status read = secrets->get(secrets->context, name, &secret, &given);
    spisor_status status = answered(secrets, read, &given, refusal);
    if (status == SPISOR_OK) {
        status = copy_key(&secret, origin, key);
    }
    secrets->release_secret(secrets->context, &secret);
    return status;
}

spisor_status endpoint_key_read(const weivel_standard_secrets *secrets, const endpoint *asked, const char *account,
                                char **key, spisor_refusal *refusal) {
    char *origin = NULL;
    if (!endpoint_origin(asked->base_url, &origin)) {
        return SPISOR_OUT_OF_MEMORY;
    }
    if (origin == NULL) {
        return SPISOR_NONE;
    }
    char *name = secret_name(asked->id, account);
    spisor_status status =
        name == NULL ? SPISOR_OUT_OF_MEMORY : read_for_origin(secrets, name, origin, key, refusal);
    spisor_memory_release(name);
    spisor_memory_release(origin);
    return status;
}

spisor_status endpoint_key_find(const weivel_standard_secrets *secrets, const char *id, const char *account,
                                spisor_refusal *refusal) {
    char *name = secret_name(id, account);
    if (name == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    weivel_standard_secret secret = WEIVEL_INIT(weivel_standard_secret);
    weivel_standard_service_refusal given = WEIVEL_INIT(weivel_standard_service_refusal);
    weivel_status read = secrets->get(secrets->context, name, &secret, &given);
    spisor_status status = answered(secrets, read, &given, refusal);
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

/** @implNote Origin and key are one secret, so no crash and no other process leaves a key beside another's origin. */
static spisor_status store_for_origin(const weivel_standard_secrets *secrets, const char *name, const char *origin,
                                      const char *key, spisor_refusal *refusal) {
    char *value = text_joined(origin, ORIGIN_END_TEXT, key, NULL);
    if (value == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    weivel_standard_service_refusal given = WEIVEL_INIT(weivel_standard_service_refusal);
    weivel_status stored = secrets->set(secrets->context, name, (const uint8_t *)value, strlen(value), &given);
    endpoint_key_release(value);
    return answered(secrets, stored, &given, refusal);
}

static spisor_status check_key(const char *key, spisor_refusal *refusal) {
    return text_is_visible(key) ? SPISOR_OK
                                : spisor_refuse(refusal, "the key is empty or holds a character other than visible ASCII",
                                                "pass the key alone, with no spaces, quotes or line breaks around it");
}

/** @implNote Plain http is let through to the user's own machine and network alone. */
static int needs_no_key(const endpoint *asked) {
    return service_takes_no_key(asked->service) || text_starts_with(asked->base_url, "http://");
}

spisor_status endpoint_key_choose(const endpoint *asked, const char *given, const char **chosen, spisor_refusal *refusal) {
    if (given != NULL && *given != '\0') {
        *chosen = given;
        return check_key(given, refusal);
    }
    if (!needs_no_key(asked)) {
        return spisor_refuse(refusal, "the key is missing", "give the key of an account there");
    }
    *chosen = NO_KEY;
    return SPISOR_OK;
}

spisor_status endpoint_key_store(const weivel_standard_secrets *secrets, const endpoint *asked, const char *account,
                                 const char *key, spisor_refusal *refusal) {
    char *origin = NULL;
    spisor_status status = check_key(key, refusal);
    if (status != SPISOR_OK) {
        return status;
    }
    status = SPISOR_OUT_OF_MEMORY;
    char *name = secret_name(asked->id, account);
    if (name != NULL && endpoint_origin(asked->base_url, &origin) && origin != NULL) {
        status = store_for_origin(secrets, name, origin, key, refusal);
    }
    spisor_memory_release(origin);
    spisor_memory_release(name);
    return status;
}

spisor_status endpoint_key_remove(const weivel_standard_secrets *secrets, const char *id, const char *account,
                                  spisor_refusal *refusal) {
    char *name = secret_name(id, account);
    if (name == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    weivel_standard_service_refusal given = WEIVEL_INIT(weivel_standard_service_refusal);
    weivel_status removed = secrets->remove(secrets->context, name, &given);
    spisor_memory_release(name);
    return answered(secrets, removed, &given, refusal);
}
