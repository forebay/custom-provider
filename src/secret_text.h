#ifndef CUSTOM_PROVIDER_SECRET_TEXT_H
#define CUSTOM_PROVIDER_SECRET_TEXT_H

/**
 * @file
 * Hides an endpoint's key in what the endpoint sends back: as it is, or with characters written as JSON escapes, `\/`,
 * `\"`, `\\` and `\u0061`, also where JSON is written inside a JSON text. Each byte of it becomes '*', so the length
 * stays and JSON stays JSON.
 */

#include <stddef.h>

/** Whether a key is long enough to be a secret, 8 characters, and not the made-up key of a server that checks none. */
int secret_is_long(const char *secret);

/**
 * Hides the key in a whole text, and at the text's end the first part of a key that was cut there, from 4 characters
 * on. A key that is not long is hidden only where no letter or digit stands beside it, since it may be a word.
 */
void secret_hide(char *text, const char *secret);

/**
 * Hides a long key in the first `length` bytes of a stream, of which more is to come.
 *
 * @return how many bytes are settled; those after them may be the key's beginning, so they wait for what follows.
 */
size_t secret_hide_in_piece(char *bytes, size_t length, const char *secret);

#endif
