#include "said_once.h"

#include <string.h>

#include "spisor/allocation.h"
#include "spisor/mutex.h"

typedef struct said_name {
    struct said_name *next;
    char *name;
} said_name;

struct said_once {
    spisor_mutex lock;
    said_name *names;
};

said_once *said_once_create(void) {
    said_once *said = spisor_memory_allocate_zeroed(1, sizeof *said);
    if (said != NULL) {
        spisor_mutex unheld = SPISOR_MUTEX_INIT;
        said->lock = unheld;
    }
    return said;
}

static void free_name(said_name *name) {
    if (name != NULL) {
        spisor_memory_release(name->name);
        spisor_memory_release(name);
    }
}

void said_once_free(said_once *said) {
    while (said != NULL && said->names != NULL) {
        said_name *first = said->names;
        said->names = first->next;
        free_name(first);
    }
    spisor_memory_release(said);
}

static int is_noted(const said_once *said, const char *name) {
    for (const said_name *noted = said->names; noted != NULL; noted = noted->next) {
        if (strcmp(noted->name, name) == 0) {
            return 1;
        }
    }
    return 0;
}

static int note(said_once *said, const char *name) {
    said_name *noted = spisor_memory_allocate_zeroed(1, sizeof *noted);
    if (noted == NULL || (noted->name = spisor_memory_duplicate_text(name)) == NULL) {
        free_name(noted);
        return 0;
    }
    said_name **end = &said->names;
    while (*end != NULL) {
        end = &(*end)->next;
    }
    *end = noted;
    return 1;
}

int said_once_is_first(said_once *said, const char *name) {
    spisor_mutex_lock(&said->lock);
    int is_first = !is_noted(said, name) && note(said, name);
    spisor_mutex_unlock(&said->lock);
    return is_first;
}

void said_once_follow(said_once *said, said_once *current, void (*say)(const void *data, const char *name),
                      const void *data) {
    spisor_mutex_lock(&said->lock);
    for (const said_name *name = current->names; name != NULL; name = name->next) {
        if (!is_noted(said, name->name)) {
            say(data, name->name);
        }
    }
    said_name *earlier = said->names;
    said->names = current->names;
    current->names = earlier;
    spisor_mutex_unlock(&said->lock);
    said_once_free(current);
}
