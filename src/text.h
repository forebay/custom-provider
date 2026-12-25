#ifndef CUSTOM_CONNECTOR_TEXT_H
#define CUSTOM_CONNECTOR_TEXT_H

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

/**
 * A copy of a stranger's text that acts on nothing that draws it, at most `most` bytes long: without control characters and
 * without the invisible ones that turn a text's direction, break a line or hide in it; freed by the caller, NULL out of
 * memory. What is no UTF-8 is ASCII afterwards.
 */
char *text_plain(const char *text, size_t most);

/** The most bytes of a name in a line for the log. */
#define TEXT_NAME_IN_LINE 60

/**
 * `before`, `name` plain and cut to TEXT_NAME_IN_LINE, and `after` as a line for the log, freed with
 * spisor_memory_release; NULL out of memory.
 */
char *text_line_about(const char *before, const char *name, const char *after);

/** Replaces every byte past ASCII with '?' when `text` is not well-formed UTF-8. */
void text_make_utf8(char *text);

#endif
