#ifndef CUSTOM_CONNECTOR_SECRET_TEXT_H
#define CUSTOM_CONNECTOR_SECRET_TEXT_H

/**
 * @file
 * Finds and hides a provider's key in a failure the provider sends back: as it is, or with characters written as JSON
 * escapes, `\/`, `\"`, `\\` and `\u0061`, also where JSON is written inside a JSON text, and at the text's end the
 * first part of a key that was cut there, from 4 characters on. A key under 8 characters is found only where no letter
 * or digit stands beside it, since it may be the made-up key of a server that checks none, and a word.
 */

#include <stddef.h>

#include "spisor/value.h"

/** Whether the key is in the text. */
int secret_is_in(const char *text, const char *secret);

/** Whether the key is in a text or a member's name of the value, at any depth. */
int secret_is_in_value(const spisor_value *value, const char *secret);

/**
 * Hides the key wherever it is in the text: each byte of it becomes '*', so the length stays and JSON stays JSON.
 *
 * @return how many characters were looked at, one looked at twice counted twice. It grows with the text's length and
 * no faster, whatever the text holds.
 */
size_t secret_hide(char *text, const char *secret);

#endif
