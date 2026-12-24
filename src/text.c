#include "text.h"

#include <stdarg.h>
#include <string.h>

#include "naula/json.h"
#include "spisor/allocation.h"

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

int text_is_header_value(const char *text) {
    const char *at = text;
    while (*at >= ' ' && *at <= '~') {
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

void text_make_lower_case(char *text) {
    for (; *text != '\0'; text++) {
        *text = lower_case(*text);
    }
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

/** The code point at `at`, of well-formed UTF-8, and how many bytes it takes. */
static unsigned long code_point_at(const unsigned char *at, size_t *length) {
    static const unsigned char LEAD_BITS[] = {0x7F, 0x1F, 0x0F, 0x07};
    *length = *at < 0x80 ? 1 : *at < 0xE0 ? 2 : *at < 0xF0 ? 3 : 4;
    unsigned long point = *at & LEAD_BITS[*length - 1];
    for (size_t index = 1; index < *length; index++) {
        point = point << 6 | (at[index] & 0x3Fu);
    }
    return point;
}

static int is_plain(unsigned long point) {
    static const unsigned long OTHERS[][2] = {{0, 0x1F},        {0x7F, 0x9F},     {0xAD, 0xAD},     {0x61C, 0x61C},
                                              {0x180E, 0x180E}, {0x200B, 0x200F}, {0x2028, 0x202E}, {0x2060, 0x206F},
                                              {0xFEFF, 0xFEFF}, {0xFFF9, 0xFFFB}, {0xE0000, 0xE0FFF}};
    for (size_t index = 0; index < sizeof OTHERS / sizeof *OTHERS; index++) {
        if (point >= OTHERS[index][0] && point <= OTHERS[index][1]) {
            return 0;
        }
    }
    return 1;
}

char *text_plain(const char *text, size_t most) {
    char *copy = spisor_memory_duplicate_text(text);
    if (copy == NULL) {
        return NULL;
    }
    text_make_utf8(copy);
    char *to = copy;
    size_t length = 0;
    for (const char *from = copy; *from != '\0'; from += length) {
        unsigned long point = code_point_at((const unsigned char *)from, &length);
        if (!is_plain(point)) {
            continue;
        }
        if ((size_t)(to - copy) + length > most) {
            break;
        }
        memmove(to, from, length);
        to += length;
    }
    *to = '\0';
    return copy;
}

char *text_line_about(const char *before, const char *name, const char *after) {
    char *plain = text_plain(name, TEXT_NAME_IN_LINE);
    char *line = plain == NULL ? NULL : text_joined(before, plain, after, NULL);
    spisor_memory_release(plain);
    return line;
}
