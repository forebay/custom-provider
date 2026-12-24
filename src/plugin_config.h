#ifndef CUSTOM_CONNECTOR_PLUGIN_CONFIG_H
#define CUSTOM_CONNECTOR_PLUGIN_CONFIG_H

#include "spisor/value.h"
#include "weivel/services.h"

/** Whether `config` can answer a setting whole, which reading the settings needs. */
int plugin_config_readable(const weivel_standard_config *config);

/** A setting_source's read over `config`, a weivel_standard_config. */
spisor_status plugin_config_read(void *config, const char *key, spisor_value_tree *tree);

#endif
