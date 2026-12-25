#ifndef CUSTOM_CONNECTOR_MODEL_QUESTION_H
#define CUSTOM_CONNECTOR_MODEL_QUESTION_H

#include "account_actions.h"
#include "cJSON.h"
#include "connector.h"

/**
 * Asks which models of a provider being added, which stands in the setting `asked` until then, its user wants: `{"ask": {"input": "models", "say", "choices"?}}`, a choice
 * `{"value", "label", "said"?, "marked"?}` whose value is a model as the setting has it. The provider is asked for its
 * models with the key, unless the entry of its service says that it lists none; the ones the entry holds stand in when it
 * does not answer, and without those the user types them. The question account_terms_ask asks comes first.
 *
 * @return OK; REFUSED for a provider that cannot be used, for a key that is needed or refused; OUT_OF_MEMORY.
 */
spisor_status model_question_ask(const custom_connector *connector, const account_request *request, cJSON *answer,
                                 spisor_refusal *refusal);

#endif
