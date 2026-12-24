#ifndef CUSTOM_PROVIDER_MODEL_QUESTION_H
#define CUSTOM_PROVIDER_MODEL_QUESTION_H

#include "cJSON.h"
#include "provider.h"

/**
 * Asks which models of an endpoint being added its user wants: `{"ask": {"input": "models", "say", "choices"?}}`, a choice
 * `{"value", "label", "said"?, "marked"?}` whose value is a model as the setting has it. The endpoint is asked for its
 * models with the key, unless the entry of its service says that it lists none; the ones the entry holds stand in when it
 * does not answer, and without those the user types them.
 *
 * @param key NULL or empty for none.
 * @return OK; REFUSED for an endpoint that cannot be used, for a key that is needed or refused; OUT_OF_MEMORY.
 */
spisor_status model_question_ask(const custom_provider *provider, const char *endpoint, const char *key, cJSON *answer,
                                 spisor_refusal *refusal);

#endif
