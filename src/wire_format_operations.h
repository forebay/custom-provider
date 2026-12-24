/**
 * @file
 * The operations of one wire_format, included by wire_format.c once for each format with WIRE_FORMAT its service's id,
 * FORMAT_NAME its name, and KEEPS_ORIGIN defined for a service that is told who answers. It has no include guard on
 * purpose: the services' types else differ by their name alone.
 */

#define SERVICE_TYPE(name) JOINED(JOINED(forebay_, WIRE_FORMAT), _##name)
#define OPERATION(name) JOINED(WIRE_FORMAT, _##name)

static spisor_status OPERATION(encode_request)(const void *service, const forebay_ir_request *request,
                                               const wire_asking *asking, wire_body *body,
                                               spisor_refusal *refusal) {
    const SERVICE_TYPE(definition) *definition = service;
    SERVICE_TYPE(encode_request_argument) argument = SPISOR_INIT(SERVICE_TYPE(encode_request_argument));
    SERVICE_TYPE(body_answer) *answer = &body->answer.WIRE_FORMAT;
    spisor_refusal given = SPISOR_INIT(spisor_refusal);
    argument.request = request;
#ifdef KEEPS_ORIGIN
    argument.origin = asking->origin;
    argument.refused = asking->refused;
    argument.refused_count = asking->refused_count;
    argument.takes_sampling = asking->takes_sampling ? 1u : 0u;
#else
    (void)asking;
#endif
    answer->size = (uint32_t)sizeof *answer;
    spisor_status status = definition->encode_request(definition->context, &argument, answer, &given);
    body->bytes = answer->bytes;
    body->length = answer->length;
    body->left_out = answer->left_out;
#ifdef KEEPS_ORIGIN
    body->last_sealed = answer->last_sealed;
#endif
    return relay_refusal(status, &given, definition->release_refusal, definition->context, refusal);
}

static void OPERATION(release_body)(const void *service, wire_body *body) {
    const SERVICE_TYPE(definition) *definition = service;
    definition->release_body(definition->context, &body->answer.WIRE_FORMAT);
    memset(body, 0, sizeof *body);
}

static spisor_status OPERATION(decode_response)(const void *service, const wire_piece *body, wire_response *response,
                                                spisor_refusal *refusal) {
    const SERVICE_TYPE(definition) *definition = service;
    SERVICE_TYPE(body_argument) argument = SPISOR_INIT(SERVICE_TYPE(body_argument));
    SERVICE_TYPE(response_answer) *answer = &response->answer.WIRE_FORMAT;
    spisor_refusal given = SPISOR_INIT(spisor_refusal);
    argument.bytes = body->bytes;
    argument.length = body->length;
#ifdef KEEPS_ORIGIN
    argument.origin = body->origin;
#endif
    answer->size = (uint32_t)sizeof *answer;
    spisor_status status = definition->decode_response(definition->context, &argument, answer, &given);
    response->response = answer->response;
    return relay_refusal(status, &given, definition->release_refusal, definition->context, refusal);
}

static void OPERATION(release_response)(const void *service, wire_response *response) {
    const SERVICE_TYPE(definition) *definition = service;
    definition->release_response(definition->context, &response->answer.WIRE_FORMAT);
    memset(response, 0, sizeof *response);
}

static spisor_status OPERATION(open_decoder)(const void *service, void **decoder, spisor_refusal *refusal) {
    const SERVICE_TYPE(definition) *definition = service;
    SERVICE_TYPE(stream_decoder) *opened = NULL;
    spisor_refusal given = SPISOR_INIT(spisor_refusal);
    spisor_status status = definition->stream_decoder_open(definition->context, &opened, &given);
    *decoder = opened;
    return relay_refusal(status, &given, definition->release_refusal, definition->context, refusal);
}

static spisor_status OPERATION(decode)(const void *service, void *decoder, const wire_piece *piece,
                                       wire_events *events, spisor_refusal *refusal) {
    const SERVICE_TYPE(definition) *definition = service;
    SERVICE_TYPE(stream_decode_argument) argument = SPISOR_INIT(SERVICE_TYPE(stream_decode_argument));
    SERVICE_TYPE(events_answer) *answer = &events->answer.WIRE_FORMAT;
    spisor_refusal given = SPISOR_INIT(spisor_refusal);
    argument.decoder = decoder;
    argument.bytes = piece->bytes;
    argument.length = piece->length;
#ifdef KEEPS_ORIGIN
    argument.origin = piece->origin;
#endif
    answer->size = (uint32_t)sizeof *answer;
    spisor_status status = piece->last
                               ? definition->stream_decode_finish(definition->context, &argument, answer, &given)
                               : definition->stream_decode(definition->context, &argument, answer, &given);
    events->events = answer->events;
    events->count = answer->event_count;
    return relay_refusal(status, &given, definition->release_refusal, definition->context, refusal);
}

static void OPERATION(release_events)(const void *service, wire_events *events) {
    const SERVICE_TYPE(definition) *definition = service;
    definition->release_events(definition->context, &events->answer.WIRE_FORMAT);
    memset(events, 0, sizeof *events);
}

static void OPERATION(release_decoder)(const void *service, void *decoder) {
    const SERVICE_TYPE(definition) *definition = service;
    definition->release_stream_decoder(definition->context, decoder);
}

static const wire_format OPERATION(format) = {
    FORMAT_NAME,                 SPELLED(WIRE_FORMAT),
    OPERATION(encode_request),   OPERATION(release_body), OPERATION(decode_response), OPERATION(release_response),
    OPERATION(open_decoder),     OPERATION(decode),       OPERATION(release_events),  OPERATION(release_decoder),
};

#undef OPERATION
#undef SERVICE_TYPE
