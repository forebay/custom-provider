#include "text.h"

#include <stdarg.h>
#include <string.h>

#include "naula/json.h"
#include "spisor/allocation.h"

#define SHORTEST_HIDDEN_SECRET 8

static size_t joined_length(const char *first, va_list rest) {
    size_t length = 0;
    for (const char *text = first; text != NULL; text = va_arg(rest, const char *)) {
        length += strlen(text);
    }
    return length;
}

char *text_joined(const char *first, ...) {
    va_list texts;
    va_start(texts, first);
    char *joined = spisor_memory_allocate(joined_length(first, texts) + 1);
    va_end(texts);
    if (joined == NULL) {
        return NULL;
    }
    char *end = joined;
    va_start(texts, first);
    for (const char *text = first; text != NULL; text = va_arg(texts, const char *)) {
        size_t length = strlen(text);
        memcpy(end, text, length);
        end += length;
    }
    va_end(texts);
    *end = '\0';
    return joined;
}

int text_is_visible(const char *text) {
    const char *at = text;
    while (*at > ' ' && *at <= '~') {
        at++;
    }
    return at != text && *at == '\0';
}

static char lower_case(char character) {
    return character >= 'A' && character <= 'Z' ? (char)(character - 'A' + 'a') : character;
}

static int is_name_character(char character) {
    char lower = lower_case(character);
    return (lower >= 'a' && lower <= 'z') || (character >= '0' && character <= '9') || character == '.' ||
           character == '_' || character == '-';
}

int text_is_name(const char *text) {
    const char *at = text;
    while (is_name_character(*at)) {
        at++;
    }
    return at != text && *at == '\0';
}

int text_equals_ignoring_case(const char *first, const char *second) {
    while (*first != '\0' && lower_case(*first) == lower_case(*second)) {
        first++;
        second++;
    }
    return *first == *second;
}

int text_starts_with(const char *text, const char *start) {
    while (*start != '\0' && lower_case(*text) == *start) {
        text++;
        start++;
    }
    return *start == '\0';
}

void text_make_utf8(char *text) {
    if (naula_json_is_valid_utf8((const unsigned char *)text, strlen(text))) {
        return;
    }
    for (char *at = text; *at != '\0'; at++) {
        if ((unsigned char)*at > '~') {
            *at = '?';
        }
    }
}

void text_hide(char *text, const char *secret) {
    size_t length = strlen(secret);
    if (length < SHORTEST_HIDDEN_SECRET) {
        return;
    }
    for (char *at = strstr(text, secret); at != NULL; at = strstr(at + length, secret)) {
        memset(at, '*', length);
    }
}
