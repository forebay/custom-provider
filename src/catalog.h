#ifndef CUSTOM_PROVIDER_CATALOG_H
#define CUSTOM_PROVIDER_CATALOG_H

#include "endpoint_list.h"
#include "forebay/connector.h"

#define CATALOG_PROVIDER_NAME "custom-provider"

/**
 * Every model of the usable endpoints, in the order configured, as `<endpointId>/<model>` named `<label> / <model>`,
 * the id standing in for a label an endpoint lacks, into the empty `answer`; OK or OUT_OF_MEMORY. A model has the
 * sizes the setting names and no others, since an invented one would have a client overfill it.
 */
spisor_status catalog_fill(const endpoint_list *endpoints, forebay_connector_models_answer *answer);

/** Frees what catalog_fill put in the answer and leaves it empty. */
void catalog_release(forebay_connector_models_answer *answer);

#endif
