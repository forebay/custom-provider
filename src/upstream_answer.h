#ifndef CUSTOM_PROVIDER_UPSTREAM_ANSWER_H
#define CUSTOM_PROVIDER_UPSTREAM_ANSWER_H

#include "serving.h"

/**
 * Answers the request with what its open call answered: a STREAM, which takes the call, a RESPONSE decoded whole, or
 * the upstream's own FAILURE; and records how the endpoint's key went.
 */
spisor_status upstream_answer(serving *request);

/** Frees a response upstream_answer decoded. NULL does nothing. */
void upstream_answer_release_response(const forebay_ir_response *response);

#endif
