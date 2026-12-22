#include "secret_text.h"

#include <string.h>

#define SHORTEST_LONG_SECRET 8
#define SHORTEST_CUT_PART 4
#define HEX_DIGITS 4

/** A secret looked for in a text, and how many of the text's characters were looked at for it so far. */
typedef struct secret_search {
    const char *text;
    size_t length;
    const char *secret;
    size_t looked_at;
} secret_search;

/** How far a secret was followed in a text: to `end`, over `matched` of its characters, `cut` 1 at the text's end. */
typedef struct secret_match {
    size_t end;
    size_t matched;
    int cut;
} secret_match;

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

/** Where the run of backslashes at `at` ends, `at` itself when there is none. */
static size_t run_end(secret_search *search, size_t at) {
    size_t end = at;
    while (end < search->length && search->text[end] == '\\') {
        end++;
    }
    search->looked_at += end - at + 1;
    return end;
}

/** Follows one character of the secret, plain or escaped, moving the match's end past it; 0 when it is another. */
static int follow(secret_search *search, char character, secret_match *match) {
    size_t at = run_end(search, match->end);
    if (at == search->length) {
        match->cut = 1;
        return 0;
    }
    int is_escaped = at > match->end;
    if (is_escaped && search->text[at] == 'u') {
        int escaped = escaped_character(search->text, search->length, at + 1);
        search->looked_at += HEX_DIGITS;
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
    return search->text[at] == character;
}

static int is_whole(const secret_match *match, const char *secret) {
    return secret[match->matched] == '\0';
}

/** @implNote A run of backslashes is one of the secret's however long it is, since each level of JSON doubles it. */
static secret_match match_at(secret_search *search, size_t at) {
    const char *secret = search->secret;
    secret_match match = {at, 0, 0};
    while (!is_whole(&match, secret) && follow(search, secret[match.matched], &match)) {
        do {
            match.matched++;
        } while (secret[match.matched] == '\\' && secret[match.matched - 1] == '\\');
    }
    match.cut = match.cut && !is_whole(&match, secret);
    return match;
}

static int is_long(const char *secret) {
    return strlen(secret) >= SHORTEST_LONG_SECRET;
}

static int is_word_character(char character) {
    char lower = (char)(character | 0x20);
    return (lower >= 'a' && lower <= 'z') || (character >= '0' && character <= '9');
}

static int stands_alone(const secret_search *search, size_t start, size_t end) {
    return (start == 0 || !is_word_character(search->text[start - 1])) &&
           (end == search->length || !is_word_character(search->text[end]));
}

/** Where the secret found at `at` ends, the text's end for one cut there; `at` when none is, or a short one's word. */
static size_t found_end(secret_search *search, size_t at) {
    secret_match match = match_at(search, at);
    size_t end = is_whole(&match, search->secret) ? match.end : at;
    if (match.cut && match.matched >= SHORTEST_CUT_PART) {
        end = search->length;
    }
    return is_long(search->secret) || stands_alone(search, at, end) ? end : at;
}

/**
 * Where the next secret from `at` on begins, `*end` its end; the text's length when there is none.
 *
 * @implNote A run of backslashes no secret begins at is passed whole. A match reads over a run in one step, so one from
 * within it would find the same, and trying each would read a body of backslashes once for every byte it has.
 */
static size_t next_secret(secret_search *search, size_t at, size_t *end) {
    while (at < search->length) {
        *end = found_end(search, at);
        if (*end > at) {
            return at;
        }
        size_t passed = run_end(search, at);
        at = passed > at ? passed : at + 1;
    }
    return search->length;
}

static secret_search search_of(const char *text, const char *secret) {
    secret_search search = {text, strlen(text), secret, 0};
    return search;
}

int secret_is_in(const char *text, const char *secret) {
    secret_search search = search_of(text, secret);
    size_t end = 0;
    return next_secret(&search, 0, &end) < search.length;
}

int secret_is_in_value(const spisor_value *value, const char *secret) {
    int found = value->kind == SPISOR_VALUE_TEXT && secret_is_in(value->text, secret);
    for (size_t index = 0; !found && value->kind == SPISOR_VALUE_LIST && index < value->count; index++) {
        found = secret_is_in_value(&value->items[index], secret);
    }
    for (size_t index = 0; !found && value->kind == SPISOR_VALUE_RECORD && index < value->count; index++) {
        found = secret_is_in(value->entries[index].key, secret) ||
                secret_is_in_value(&value->entries[index].value, secret);
    }
    return found;
}

size_t secret_hide(char *text, const char *secret) {
    secret_search search = search_of(text, secret);
    size_t end = 0;
    for (size_t at = next_secret(&search, 0, &end); at < search.length; at = next_secret(&search, end, &end)) {
        memset(text + at, '*', end - at);
    }
    return search.looked_at;
}
