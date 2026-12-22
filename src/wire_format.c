#include "wire_format.h"

#include <string.h>

#include "relay.h"

#define PASTED(first, second) first##second
#define JOINED(first, second) PASTED(first, second)
#define QUOTED(name) #name
#define SPELLED(name) QUOTED(name)

#define WIRE_FORMAT openai
#include "wire_format_operations.h"
#undef WIRE_FORMAT

#define WIRE_FORMAT gemini
#include "wire_format_operations.h"
#undef WIRE_FORMAT

#define WIRE_FORMAT anthropic
#include "wire_format_operations.h"
#undef WIRE_FORMAT

const wire_format *wire_format_named(const char *name) {
    static const wire_format *const FORMATS[] = {&openai_format, &gemini_format, &anthropic_format};
    for (size_t index = 0; name != NULL && index < sizeof FORMATS / sizeof FORMATS[0]; index++) {
        if (strcmp(FORMATS[index]->name, name) == 0) {
            return FORMATS[index];
        }
    }
    return NULL;
}

const char *wire_format_names(void) {
    return "openai, gemini and anthropic";
}

const char *wire_services_find(wire_services *services, wire_service_lookup lookup, void *data) {
    services->openai = lookup(data, openai_format.name);
    services->gemini = lookup(data, gemini_format.name);
    services->anthropic = lookup(data, anthropic_format.name);
    if (services->openai == NULL) {
        return openai_format.name;
    }
    if (services->gemini == NULL) {
        return gemini_format.name;
    }
    return services->anthropic == NULL ? anthropic_format.name : NULL;
}

wire_codec wire_codec_of(const wire_services *services, const wire_format *format) {
    wire_codec codec = {format, services->openai};
    if (format == &gemini_format) {
        codec.service = services->gemini;
    } else if (format == &anthropic_format) {
        codec.service = services->anthropic;
    }
    return codec;
}
