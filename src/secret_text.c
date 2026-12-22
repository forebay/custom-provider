#include "secret_text.h"

#include <string.h>

#define SHORTEST_LONG_SECRET 8
#define SHORTEST_CUT_PART 4
#define HEX_DIGITS 4

/** How far a secret was followed in a text: to `end`, over `matched` of its characters, `cut` 1 at the text's end. */
typedef struct secret_match {
    size_t end;
    size_t matched;
    int cut;
} secret_match;

int secret_is_long(const char *secret) {
    return strlen(secret) >= SHORTEST_LONG_SECRET;
}

static int hex_digit(char character) {
    if (character >= '0' && character <= '9') {
        return character - '0';
    }
    char lower = (char)(character | 0x20);
    return lower >= 'a' && lower <= 'f' ? lower - 'a' + 10 : -1;
}

/** The character the four hex digits at `at` are, -1 for none, -2 when the text ends within them. */
static int escaped_character(const char *text, size_t length, size_t at) {
    int character = 0;
    for (size_t index = at; index < at + HEX_DIGITS; index++) {
        if (index == length) {
            return -2;
        }
        int digit = hex_digit(text[index]);
        if (digit < 0) {
            return -1;
        }
        character = character * 16 + digit;
    }
    return character;
}

/** Follows one character of the secret, plain or escaped, moving the match's end past it; 0 when it is another. */
static int follow(const char *text, size_t length, char character, secret_match *match) {
    size_t at = match->end;
    while (at < length && text[at] == '\\') {
        at++;
    }
    if (at == length) {
        match->cut = 1;
        return 0;
    }
    int is_escaped = at > match->end;
    if (is_escaped && text[at] == 'u') {
        int escaped = escaped_character(text, length, at + 1);
        match->cut = escaped == -2;
        if (escaped == character) {
            match->end = at + 1 + HEX_DIGITS;
            return 1;
        }
    }
    if (is_escaped && character == '\\') {
        match->end = at;
        return 1;
    }
    match->end = at + 1;
    return text[at] == character;
}

static int is_whole(const secret_match *match, const char *secret) {
    return secret[match->matched] == '\0';
}

/** @implNote A run of backslashes is one of the secret's however long it is, since each level of JSON doubles it. */
static secret_match match_at(const char *text, size_t length, size_t at, const char *secret) {
    secret_match match = {at, 0, 0};
    while (!is_whole(&match, secret) && follow(text, length, secret[match.matched], &match)) {
        do {
            match.matched++;
        } while (secret[match.matched] == '\\' && secret[match.matched - 1] == '\\');
    }
    match.cut = match.cut && !is_whole(&match, secret);
    return match;
}

static int is_word_character(char character) {
    char lower = (char)(character | 0x20);
    return (lower >= 'a' && lower <= 'z') || (character >= '0' && character <= '9');
}

static int stands_alone(const char *text, size_t length, size_t start, size_t end) {
    return (start == 0 || !is_word_character(text[start - 1])) && (end == length || !is_word_character(text[end]));
}

/** Where the secret found at `at` ends, the text's end for one cut there; `at` when none is, or a short one's word. */
static size_t found_end(const char *text, size_t length, size_t at, const char *secret) {
    secret_match match = match_at(text, length, at, secret);
    size_t end = is_whole(&match, secret) ? match.end : at;
    if (match.cut && match.matched >= SHORTEST_CUT_PART) {
        end = length;
    }
    return secret_is_long(secret) || stands_alone(text, length, at, end) ? end : at;
}

void secret_hide(char *text, const char *secret) {
    size_t length = strlen(text);
    for (size_t at = 0; at < length;) {
        size_t end = found_end(text, length, at, secret);
        memset(text + at, '*', end - at);
        at = end > at ? end : at + 1;
    }
}

size_t secret_hide_in_piece(char *bytes, size_t length, const char *secret) {
    size_t at = 0;
    while (at < length) {
        secret_match match = match_at(bytes, length, at, secret);
        if (match.cut) {
            return at;
        }
        if (is_whole(&match, secret)) {
            memset(bytes + at, '*', match.end - at);
            at = match.end;
        } else {
            at++;
        }
    }
    return length;
}
