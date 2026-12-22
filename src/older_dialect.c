#include "older_dialect.h"

#include <string.h>

#include "spisor/allocation.h"

#define OLD_MAXIMUM "max_tokens"
#define NOTE_COUNT 2

static const spisor_entry NOTES[NOTE_COUNT] = {
    {"$openai.maxTokensField", 22, {SPISOR_VALUE_TEXT, 0, 0, OLD_MAXIMUM, sizeof OLD_MAXIMUM - 1, NULL, NULL, 0}},
    {"$openai.streamOptionsIsAbsent", 29, {SPISOR_VALUE_BOOLEAN, 1, 0, NULL, 0, NULL, NULL, 0}},
};

static int is_note(const spisor_entry *entry) {
    return strcmp(entry->key, NOTES[0].key) == 0 || strcmp(entry->key, NOTES[1].key) == 0;
}

int older_dialect_ask(forebay_ir_request *request, older_dialect *older) {
    const spisor_value *given = request->extensions;
    size_t given_count = given != NULL && given->kind == SPISOR_VALUE_RECORD ? given->count : 0;
    memset(older, 0, sizeof *older);
    older->entries = spisor_memory_allocate_zeroed(given_count + NOTE_COUNT, sizeof *older->entries);
    if (older->entries == NULL) {
        return 0;
    }
    size_t count = 0;
    for (size_t index = 0; index < given_count; index++) {
        if (!is_note(&given->entries[index])) {
            older->entries[count++] = given->entries[index];
        }
    }
    memcpy(older->entries + count, NOTES, sizeof NOTES);
    older->extensions.kind = SPISOR_VALUE_RECORD;
    older->extensions.entries = older->entries;
    older->extensions.count = count + NOTE_COUNT;
    request->extensions = &older->extensions;
    return 1;
}
