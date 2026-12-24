#ifndef CUSTOM_CONNECTOR_CATALOG_H
#define CUSTOM_CONNECTOR_CATALOG_H

#include "provider_list.h"
#include "forebay/connector.h"

#define CATALOG_CONNECTOR_NAME "custom-connector"

/**
 * Every model of the usable providers, in the order configured, as `<providerId>/<model>` named `<label> / <model>`,
 * the id standing in for a label a provider lacks, into the empty `answer`; OK or OUT_OF_MEMORY. A model has the
 * sizes the setting names and no others, since an invented one would have a client overfill it.
 */
spisor_status catalog_fill(const provider_list *providers, forebay_connector_models_answer *answer);

/** Frees what catalog_fill put in the answer and leaves it empty. */
void catalog_release(forebay_connector_models_answer *answer);

#endif
