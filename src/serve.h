#ifndef CUSTOM_CONNECTOR_SERVE_H
#define CUSTOM_CONNECTOR_SERVE_H

#include "connector.h"

/**
 * Serves one request into the empty `answer`, whose `message` is written only when its size reaches it.
 *
 * @return OK, whatever became of the request; OUT_OF_MEMORY with the answer empty.
 */
spisor_status serve_request(const custom_connector *connector, const forebay_connector_handle_argument *argument,
                            forebay_connector_handle_answer *answer);

/** Answers a call that came once the connector was ended. */
spisor_status serve_stopped(forebay_connector_handle_answer *answer);

/** Frees what serve_request put in the answer, a stream apart, and leaves it empty. */
void serve_release(forebay_connector_handle_answer *answer);

#endif
