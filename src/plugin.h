#ifndef CUSTOM_CONNECTOR_PLUGIN_H
#define CUSTOM_CONNECTOR_PLUGIN_H

/** Frees every ended activation, called as the library is unloaded, after which no holder can reach its code. */
void plugin_release_ended_activations(void);

#endif
