#include "connector_settings.h"

#include <string.h>

#include "spisor/allocation.h"
#include "text.h"

#define MILLISECONDS_PER_SECOND 1000

/** The bounds of a number setting, both allowed, its default as plugin.json has it, and how a problem spells them. */
typedef struct number_setting {
    const char *key;
    double least;
    double most;
    double otherwise;
    const char *problem;
} number_setting;

static const number_setting IDLE_SECONDS = {
    "idle_seconds", 1, 86400, 600, " must be a number from 1 to 86400, so its default 600 stands in"};
static const number_setting REQUEST_SECONDS = {
    "request_seconds", 1, 86400, 3600, " must be a number from 1 to 86400, so its default 3600 stands in"};
static const number_setting BODY_LIMIT_BYTES = {
    "body_limit_bytes", 1, 1073741824, 33554432,
    " must be a number from 1 to 1073741824, so its default 33554432 stands in"};

/** Reads the setting into the empty tree; REFUSED, naming it, when the settings cannot be read. */
static spisor_status read_setting(const setting_source *source, const char *key, spisor_value_tree *tree,
                                  spisor_refusal *refusal) {
    spisor_status status = source->read(source->data, key, tree);
    if (status == SPISOR_OK || status == SPISOR_OUT_OF_MEMORY) {
        return status;
    }
    char *detail = text_joined("the ", key, " setting of custom-connector cannot be read", NULL);
    status = detail == NULL ? SPISOR_OUT_OF_MEMORY : spisor_refuse(refusal, detail, NULL);
    spisor_memory_release(detail);
    return status;
}

/** Reads a number, its default for one that is out of its range or no number, which is added to the problems. */
static spisor_status read_number(const setting_source *source, const number_setting *setting,
                                 connector_settings *settings, double *number, spisor_refusal *refusal) {
    spisor_value_tree tree = SPISOR_INIT(spisor_value_tree);
    spisor_status status = read_setting(source, setting->key, &tree, refusal);
    if (status != SPISOR_OK) {
        return status;
    }
    int in_range = tree.root.kind == SPISOR_VALUE_NUMBER && tree.root.number >= setting->least &&
                   tree.root.number <= setting->most;
    *number = in_range ? tree.root.number : setting->otherwise;
    spisor_value_release(&tree);
    if (in_range) {
        return SPISOR_OK;
    }
    char *problem = text_joined("the ", setting->key, " setting of custom-connector", setting->problem, NULL);
    settings->problems[settings->problem_count] = problem;
    settings->problem_count += problem != NULL ? 1u : 0u;
    return problem == NULL ? SPISOR_OUT_OF_MEMORY : SPISOR_OK;
}

static spisor_status read_providers(const setting_source *source, const runtime_http *http, provider_list *providers,
                                    spisor_refusal *refusal) {
    spisor_value_tree tree = SPISOR_INIT(spisor_value_tree);
    spisor_status status = read_setting(source, "providers", &tree, refusal);
    return status == SPISOR_OK ? provider_list_read(http, source->services, &tree, providers, refusal) : status;
}

static spisor_status read_numbers(const setting_source *source, connector_settings *settings,
                                  spisor_refusal *refusal) {
    double idle_seconds = 0;
    double request_seconds = 0;
    double body_limit = 0;
    spisor_status status = read_number(source, &IDLE_SECONDS, settings, &idle_seconds, refusal);
    if (status == SPISOR_OK) {
        status = read_number(source, &REQUEST_SECONDS, settings, &request_seconds, refusal);
    }
    if (status == SPISOR_OK) {
        status = read_number(source, &BODY_LIMIT_BYTES, settings, &body_limit, refusal);
    }
    settings->idle_milliseconds = (uint32_t)(idle_seconds * MILLISECONDS_PER_SECOND);
    settings->request_milliseconds = (uint32_t)(request_seconds * MILLISECONDS_PER_SECOND);
    settings->body_limit = (size_t)body_limit;
    return status;
}

spisor_status connector_settings_read(const setting_source *source, const runtime_http *http,
                                     connector_settings *settings, spisor_refusal *refusal) {
    memset(settings, 0, sizeof *settings);
    spisor_status status = read_numbers(source, settings, refusal);
    return status == SPISOR_OK ? read_providers(source, http, &settings->providers, refusal) : status;
}

spisor_status connector_asked_read(const setting_source *source, const runtime_http *http, provider_list *asked,
                                  spisor_refusal *refusal) {
    memset(asked, 0, sizeof *asked);
    spisor_value_tree tree = SPISOR_INIT(spisor_value_tree);
    spisor_status status = read_setting(source, "asked", &tree, refusal);
    if (status != SPISOR_OK || tree.root.kind == SPISOR_VALUE_LIST) {
        return status == SPISOR_OK ? provider_list_read(http, source->services, &tree, asked, refusal) : status;
    }
    spisor_value_release(&tree);
    return SPISOR_OK;
}

void connector_settings_release(connector_settings *settings) {
    for (size_t index = 0; index < settings->problem_count; index++) {
        spisor_memory_release(settings->problems[index]);
    }
    settings->problem_count = 0;
    provider_list_release(&settings->providers);
}
