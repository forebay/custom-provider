#ifndef CUSTOM_PROVIDER_TEXT_H
#define CUSTOM_PROVIDER_TEXT_H

#include <stddef.h>

/** The texts up to the ending NULL joined into one, freed with spisor_memory_release; NULL out of memory. */
char *text_joined(const char *first, ...);

/** Whether every byte is a visible ASCII character, none of them a space, and there is at least one. */
int text_is_visible(const char *text);

/** Whether every byte is a letter, a digit, '.', '_' or '-', and there is at least one. */
int text_is_name(const char *text);

/** Whether every byte is a printable ASCII character, a space among them, and there is at least one. */
int text_is_header_value(const char *text);

/** Whether two texts are equal ignoring the case of ASCII letters. */
int text_equals_ignoring_case(const char *first, const char *second);

/** Turns every ASCII capital into its small letter. */
void text_make_lower_case(char *text);

/** Whether `text` starts with `start`, which is in lower case, ignoring the case of its ASCII letters. */
int text_starts_with(const char *text, const char *start);

/** Replaces every byte past ASCII with '?' when `text` is not well-formed UTF-8. */
void text_make_utf8(char *text);

#endif
