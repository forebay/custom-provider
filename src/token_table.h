#ifndef CUSTOM_PROVIDER_TOKEN_TABLE_H
#define CUSTOM_PROVIDER_TOKEN_TABLE_H

#include <stdint.h>

#include "runtime/http.h"

/** One upstream request, under the token its handle argument carried. */
typedef struct token_entry token_entry;

/**
 * The upstream requests running now, by token, each with its cancel, so `cancel` ends the one it names from any thread
 * until its call answers; the most recent one under a token is the one a cancellation of it reaches. And the calls
 * inside the plugin, counted, so ending the table waits for them.
 */
typedef struct token_table token_table;

/** An empty table over the http whose cancels it holds; NULL out of memory. */
token_table *token_table_create(const runtime_http *http);

/** Frees the table; every request must have been removed. NULL does nothing. */
void token_table_free(token_table *table);

/** Counts a call into the plugin, left with token_table_leave; 0, counting nothing, once the table was ended. */
int token_table_enter(token_table *table);
void token_table_leave(token_table *table);

/**
 * Ends the table for good: no call enters it any more, every request running or added later is cancelled, and it
 * returns once every call that entered has left. The table stays usable, since a stream may still be held.
 */
void token_table_end(token_table *table);

/** Registers a request, cancelled at once when the table was ended; NULL out of memory. */
token_entry *token_table_add(token_table *table, uint64_t token, runtime_http_cancel *cancel);

/** Forgets a request and frees it, after which no cancellation reaches its cancel. NULL does nothing. */
void token_table_remove(token_table *table, token_entry *entry);

/** Takes the request's token from it, since its call has answered: only ending the table cancels it from now on. */
void token_table_answered(token_table *table, token_entry *entry);

/** Cancels the most recent request under `token`; a token none carries does nothing. */
void token_table_cancel(token_table *table, uint64_t token);

/** Whether the request was cancelled. */
int token_table_cancelled(token_table *table, const token_entry *entry);

#endif
