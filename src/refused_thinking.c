#include "refused_thinking.h"

#include <string.h>

#include "spisor/allocation.h"
#include "spisor/mutex.h"

struct refused_thinking {
    spisor_mutex lock;
    uint64_t marks[REFUSED_THINKING_MOST];
    size_t count;
    /** The place of the next mark, which is the oldest one's once all are taken. */
    size_t next;
};

refused_thinking *refused_thinking_create(void) {
    refused_thinking *refused = spisor_memory_allocate_zeroed(1, sizeof *refused);
    if (refused != NULL) {
        spisor_mutex unheld = SPISOR_MUTEX_INIT;
        refused->lock = unheld;
    }
    return refused;
}

void refused_thinking_free(refused_thinking *refused) {
    spisor_memory_release(refused);
}

void refused_thinking_note(refused_thinking *refused, uint64_t mark) {
    spisor_mutex_lock(&refused->lock);
    refused->marks[refused->next] = mark;
    refused->next = (refused->next + 1) % REFUSED_THINKING_MOST;
    refused->count += refused->count < REFUSED_THINKING_MOST ? 1u : 0u;
    spisor_mutex_unlock(&refused->lock);
}

size_t refused_thinking_copy(refused_thinking *refused, uint64_t marks[REFUSED_THINKING_MOST]) {
    spisor_mutex_lock(&refused->lock);
    size_t count = refused->count;
    memcpy(marks, refused->marks, count * sizeof *marks);
    spisor_mutex_unlock(&refused->lock);
    return count;
}
