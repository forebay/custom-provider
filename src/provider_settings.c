#include "provider_settings.h"

#include <string.h>

#include "spisor/allocation.h"
#include "text.h"

#define MILLISECONDS_PER_SECOND 1000
#define MOST_IDLE_SECONDS 86400
#define MOST_BODY_BYTES 1073741824

/** The bounds of a number setting, both allowed, and how a refusal spells them. */
typedef struct number_setting {
    const char *key;
    double least;
    double most;
    const char *range;
} number_setting;

static const number_setting IDLE_SECONDS = {"idle_seconds", 1, MOST_IDLE_SECONDS, "1 to 86400"};
static const number_setting BODY_LIMIT_BYTES = {"body_limit_bytes", 1, MOST_BODY_BYTES, "1 to 1073741824"};

static spisor_status refuse_setting(const char *key, const char *problem, const char *range,
                                    spisor_refusal *refusal) {
    char *detail = text_joined("the ", key, " setting of custom-provider ", problem, range, NULL);
    spisor_status status = detail == NULL ? SPISOR_OUT_OF_MEMORY : spisor_refuse(refusal, detail, NULL);
    spisor_memory_release(detail);
    return status;
}

/** Reads the setting into the empty tree; REFUSED, naming it, when the settings cannot be read. */
static spisor_status read_setting(const setting_source *source, const char *key, spisor_value_tree *tree,
                                  spisor_refusal *refusal) {
    spisor_status status = source->read(source->data, key, tree);
    return status == SPISOR_OK || status == SPISOR_OUT_OF_MEMORY
               ? status
               : refuse_setting(key, "cannot be read", "", refusal);
}

static spisor_status read_number(const setting_source *source, const number_setting *setting, double *number,
                                 spisor_refusal *refusal) {
    spisor_value_tree tree = SPISOR_INIT(spisor_value_tree);
    spisor_status status = read_setting(source, setting->key, &tree, refusal);
    if (status != SPISOR_OK) {
        return status;
    }
    int in_range = tree.root.kind == SPISOR_VALUE_NUMBER && tree.root.number >= setting->least &&
                   tree.root.number <= setting->most;
    *number = in_range ? tree.root.number : 0;
    spisor_value_release(&tree);
    return in_range ? SPISOR_OK : refuse_setting(setting->key, "must be a number from ", setting->range, refusal);
}

static spisor_status read_endpoints(const setting_source *source, endpoint_list *endpoints, spisor_refusal *refusal) {
    spisor_value_tree tree = SPISOR_INIT(spisor_value_tree);
    spisor_status status = read_setting(source, "endpoints", &tree, refusal);
    return status == SPISOR_OK ? endpoint_list_read(&tree, endpoints, refusal) : status;
}

spisor_status provider_settings_read(const setting_source *source, provider_settings *settings,
                                     spisor_refusal *refusal) {
    double idle_seconds = 0;
    double body_limit = 0;
    memset(settings, 0, sizeof *settings);
    spisor_status status = read_number(source, &IDLE_SECONDS, &idle_seconds, refusal);
    if (status == SPISOR_OK) {
        status = read_number(source, &BODY_LIMIT_BYTES, &body_limit, refusal);
    }
    if (status == SPISOR_OK) {
        status = read_endpoints(source, &settings->endpoints, refusal);
    }
    settings->idle_milliseconds = (uint32_t)(idle_seconds * MILLISECONDS_PER_SECOND);
    settings->body_limit = (size_t)body_limit;
    return status;
}

void provider_settings_release(provider_settings *settings) {
    endpoint_list_release(&settings->endpoints);
}
