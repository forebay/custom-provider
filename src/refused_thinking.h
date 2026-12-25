#ifndef CUSTOM_CONNECTOR_REFUSED_THINKING_H
#define CUSTOM_CONNECTOR_REFUSED_THINKING_H

#include <stddef.h>
#include <stdint.h>

/** The most marks kept, the oldest given up first; a conversation whose mark is gone is refused once more. */
#define REFUSED_THINKING_MOST 256

/** The marks of the sealed thinking a provider refused to read, kept while the connector runs, asked from any thread. */
typedef struct refused_thinking refused_thinking;

/** An empty one; NULL out of memory. */
refused_thinking *refused_thinking_create(void);

/** Frees it. NULL does nothing. */
void refused_thinking_free(refused_thinking *refused);

void refused_thinking_note(refused_thinking *refused, uint64_t mark);

/** Copies the marks kept into `marks`; how many. */
size_t refused_thinking_copy(refused_thinking *refused, uint64_t marks[REFUSED_THINKING_MOST]);

#endif
