#include "wire_format.h"

#include <string.h>

#include "relay.h"

#define PASTED(first, second) first##second
#define JOINED(first, second) PASTED(first, second)
#define QUOTED(name) #name
#define SPELLED(name) QUOTED(name)

#define WIRE_FORMAT openai
#define FORMAT_NAME "openai"
#include "wire_format_operations.h"
#undef FORMAT_NAME
#undef WIRE_FORMAT

#define WIRE_FORMAT responses
#define FORMAT_NAME "openai-responses"
#define KEEPS_ORIGIN
#include "wire_format_operations.h"
#undef KEEPS_ORIGIN
#undef FORMAT_NAME
#undef WIRE_FORMAT

#define WIRE_FORMAT gemini
#define FORMAT_NAME "gemini"
#include "wire_format_operations.h"
#undef FORMAT_NAME
#undef WIRE_FORMAT

#define WIRE_FORMAT anthropic
#define FORMAT_NAME "anthropic"
#include "wire_format_operations.h"
#undef FORMAT_NAME
#undef WIRE_FORMAT

const wire_format *wire_format_named(const char *name) {
    static const wire_format *const FORMATS[] = {&openai_format, &responses_format, &gemini_format,
                                                &anthropic_format};
    for (size_t index = 0; name != NULL && index < sizeof FORMATS / sizeof FORMATS[0]; index++) {
        if (strcmp(FORMATS[index]->name, name) == 0) {
            return FORMATS[index];
        }
    }
    return NULL;
}

const char *wire_format_names(void) {
    return "openai, openai-responses, gemini and anthropic";
}

const char *wire_services_find(wire_services *services, wire_service_lookup lookup, void *data) {
    services->openai = lookup(data, openai_format.service_id);
    services->responses = lookup(data, responses_format.service_id);
    services->gemini = lookup(data, gemini_format.service_id);
    services->anthropic = lookup(data, anthropic_format.service_id);
    if (services->openai == NULL) {
        return openai_format.service_id;
    }
    if (services->responses == NULL) {
        return responses_format.service_id;
    }
    if (services->gemini == NULL) {
        return gemini_format.service_id;
    }
    return services->anthropic == NULL ? anthropic_format.service_id : NULL;
}

wire_codec wire_codec_of(const wire_services *services, const wire_format *format) {
    wire_codec codec = {format, services->openai};
    if (format == &responses_format) {
        codec.service = services->responses;
    } else if (format == &gemini_format) {
        codec.service = services->gemini;
    } else if (format == &anthropic_format) {
        codec.service = services->anthropic;
    }
    return codec;
}
