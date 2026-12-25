#ifndef CUSTOM_CONNECTOR_UPSTREAM_ANSWER_H
#define CUSTOM_CONNECTOR_UPSTREAM_ANSWER_H

#include "serving.h"

/**
 * Answers the request with what its open call answered: a STREAM when it asks for one, which takes the call and the key
 * and holds the events of a whole answer when the server ignored `stream`; else a RESPONSE decoded whole; or the
 * upstream's own FAILURE, an error inside a 2xx among them, whose limit or refused key is recorded.
 */
spisor_status upstream_answer(serving *request);

/** Frees a response upstream_answer decoded. NULL does nothing. */
void upstream_answer_release_response(const forebay_ir_response *response);

#endif
