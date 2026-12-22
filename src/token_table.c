#include "token_table.h"

#include "pause.h"
#include "spisor/allocation.h"
#include "spisor/mutex.h"

struct token_entry {
    uint64_t token;
    runtime_http_cancel *cancel;
    int cancelled;
    int answered;
    token_entry *next;
};

struct token_table {
    spisor_mutex lock;
    const runtime_http *http;
    token_entry *newest;
    int ended;
    size_t calls;
};

token_table *token_table_create(const runtime_http *http) {
    token_table *table = spisor_memory_allocate_zeroed(1, sizeof *table);
    if (table != NULL) {
        spisor_mutex unheld = SPISOR_MUTEX_INIT;
        table->lock = unheld;
        table->http = http;
    }
    return table;
}

void token_table_free(token_table *table) {
    spisor_memory_release(table);
}

int token_table_enter(token_table *table) {
    spisor_mutex_lock(&table->lock);
    int entered = !table->ended;
    table->calls += (size_t)entered;
    spisor_mutex_unlock(&table->lock);
    return entered;
}

void token_table_leave(token_table *table) {
    spisor_mutex_lock(&table->lock);
    table->calls--;
    spisor_mutex_unlock(&table->lock);
}

/**
 * Cancels the request, under the table's lock.
 *
 * @implNote Under the lock, since the request's removal, which takes it too, frees the cancel next.
 */
static void cancel_entry(const token_table *table, token_entry *entry) {
    entry->cancelled = 1;
    table->http->cancel(table->http->context, entry->cancel, NULL);
}

static int has_calls(token_table *table) {
    spisor_mutex_lock(&table->lock);
    int running = table->calls > 0;
    spisor_mutex_unlock(&table->lock);
    return running;
}

void token_table_end(token_table *table) {
    spisor_mutex_lock(&table->lock);
    table->ended = 1;
    for (token_entry *entry = table->newest; entry != NULL; entry = entry->next) {
        cancel_entry(table, entry);
    }
    spisor_mutex_unlock(&table->lock);
    while (has_calls(table)) {
        pause_briefly();
    }
}

token_entry *token_table_add(token_table *table, uint64_t token, runtime_http_cancel *cancel) {
    token_entry *entry = spisor_memory_allocate_zeroed(1, sizeof *entry);
    if (entry == NULL) {
        return NULL;
    }
    entry->token = token;
    entry->cancel = cancel;
    spisor_mutex_lock(&table->lock);
    entry->next = table->newest;
    table->newest = entry;
    if (table->ended) {
        cancel_entry(table, entry);
    }
    spisor_mutex_unlock(&table->lock);
    return entry;
}

void token_table_remove(token_table *table, token_entry *entry) {
    if (entry == NULL) {
        return;
    }
    spisor_mutex_lock(&table->lock);
    for (token_entry **link = &table->newest; *link != NULL; link = &(*link)->next) {
        if (*link == entry) {
            *link = entry->next;
            break;
        }
    }
    spisor_mutex_unlock(&table->lock);
    spisor_memory_release(entry);
}

void token_table_answered(token_table *table, token_entry *entry) {
    spisor_mutex_lock(&table->lock);
    entry->answered = 1;
    spisor_mutex_unlock(&table->lock);
}

void token_table_cancel(token_table *table, uint64_t token) {
    spisor_mutex_lock(&table->lock);
    for (token_entry *entry = table->newest; entry != NULL; entry = entry->next) {
        if (entry->token == token && !entry->answered) {
            cancel_entry(table, entry);
            break;
        }
    }
    spisor_mutex_unlock(&table->lock);
}

int token_table_cancelled(token_table *table, const token_entry *entry) {
    spisor_mutex_lock(&table->lock);
    int cancelled = entry->cancelled;
    spisor_mutex_unlock(&table->lock);
    return cancelled;
}
