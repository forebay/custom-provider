#ifndef CUSTOM_CONNECTOR_OUTPUT_LIMIT_H
#define CUSTOM_CONNECTOR_OUTPUT_LIMIT_H

#include "forebay/ir.h"
#include "wire_format.h"

/**
 * Has the request ask for `most` tokens where it names more or no maximum, 0 for a model whose limit nobody stated.
 *
 * A thinking budget counts inside the maximum, so one beside a lowered maximum is lowered in proportion, into
 * `thinking`, which must outlive the request. An Anthropic request whose maximum has no room for the least budget is
 * sent without thinking.
 *
 * @return whether the request had named more.
 */
int output_limit_ask(forebay_ir_request *request, uint64_t most, const wire_format *format,
                     forebay_ir_thinking *thinking);

#endif
