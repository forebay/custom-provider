#ifndef CUSTOM_PROVIDER_TEXT_H
#define CUSTOM_PROVIDER_TEXT_H

#include <stddef.h>

/** The texts up to the ending NULL joined into one, freed with spisor_memory_release; NULL out of memory. */
char *text_joined(const char *first, ...);

/** Whether every byte is a visible ASCII character, none of them a space, and there is at least one. */
int text_is_visible(const char *text);

/** Whether every byte is a letter, a digit, '.', '_' or '-', and there is at least one. */
int text_is_name(const char *text);

/** Whether two texts are equal ignoring the case of ASCII letters. */
int text_equals_ignoring_case(const char *first, const char *second);

/** Whether `text` starts with `start`, which is in lower case, ignoring the case of its ASCII letters. */
int text_starts_with(const char *text, const char *start);

/** Replaces every byte past ASCII with '?' when `text` is not well-formed UTF-8. */
void text_make_utf8(char *text);

/**
 * Overwrites every occurrence of `secret` in `text` with '*'.
 *
 * @implNote A secret of fewer than 8 bytes is the made-up key of a server that checks none, and hiding it would only
 * garble the text.
 */
void text_hide(char *text, const char *secret);

#endif
