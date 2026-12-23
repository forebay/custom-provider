#include "plugin_config.h"

#include <string.h>

_Static_assert(sizeof(spisor_value) == sizeof(weivel_standard_value),
               "a weivel value is read as spisor's, which restates it member for member");

int plugin_config_readable(const weivel_standard_config *config) {
    return WEIVEL_STANDARD_OFFERS(weivel_standard_config, config, get_tree) &&
           WEIVEL_STANDARD_OFFERS(weivel_standard_config, config, release_tree);
}

spisor_status plugin_config_read(void *data, const char *key, spisor_value_tree *tree) {
    const weivel_standard_config *config = data;
    weivel_standard_value_tree read = WEIVEL_INIT(weivel_standard_value_tree);
    weivel_status status = config->get_tree(config->context, key, &read, NULL);
    if (status == WEIVEL_STATUS_NONE) {
        return SPISOR_OK;
    }
    if (status != WEIVEL_STATUS_OK) {
        return status == WEIVEL_STATUS_OUT_OF_MEMORY ? SPISOR_OUT_OF_MEMORY : SPISOR_REFUSED;
    }
    spisor_value root;
    memcpy(&root, &read.root, sizeof root);
    spisor_status built = spisor_value_build(&root, tree);
    config->release_tree(config->context, &read);
    return built;
}
