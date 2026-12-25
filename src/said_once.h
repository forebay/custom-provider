#ifndef CUSTOM_CONNECTOR_SAID_ONCE_H
#define CUSTOM_CONNECTOR_SAID_ONCE_H

/** The names something was already said of, asked from any thread. */
typedef struct said_once said_once;

/** An empty one; NULL out of memory. */
said_once *said_once_create(void);

/** Frees it. NULL does nothing. */
void said_once_free(said_once *said);

/** Whether `name` is asked about for the first time; 0 too when it cannot be noted, out of memory. */
int said_once_is_first(said_once *said, const char *name);

/**
 * Has `say` say each name of `current` that `said` does not hold, in the order they were noted, and `said` hold those of
 * `current` alone from then on. `current` is freed.
 */
void said_once_follow(said_once *said, said_once *current, void (*say)(const void *data, const char *name),
                      const void *data);

#endif
