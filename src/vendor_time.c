#include "vendor_time.h"

#include <math.h>
#include <string.h>

#define MILLISECONDS_PER_DAY 86400000.0
#define MILLISECONDS_PER_HOUR 3600000.0
#define MILLISECONDS_PER_MINUTE 60000.0
#define MILLISECONDS_PER_SECOND 1000.0
#define MONTHS "JanFebMarAprMayJunJulAugSepOctNovDec"
#define MONTH_LETTERS 3
/** The first year of two digits, RFC 850's, that is of the 1900s and not of the 2000s. */
#define FIRST_YEAR_OF_THE_1900S 70

typedef struct civil_time {
    long year;
    long month;
    long day;
    long hour;
    long minute;
    long second;
} civil_time;

static int is_digit(char character) {
    return character >= '0' && character <= '9';
}

/** The member a letter of a form stands for, NULL for a character that stands for itself. */
static long *member_of(civil_time *time, char letter) {
    switch (letter) {
    case 'Y':
        return &time->year;
    case 'n':
        return &time->month;
    case 'D':
        return &time->day;
    case 'h':
        return &time->hour;
    case 'm':
        return &time->minute;
    case 's':
        return &time->second;
    default:
        return NULL;
    }
}

static char lower(char character) {
    return character >= 'A' && character <= 'Z' ? (char)(character + ('a' - 'A')) : character;
}

/** The text after `name`, its letters in either case, NULL when it does not begin with it. */
static const char *after_name(const char *text, const char *name, size_t length) {
    for (size_t index = 0; index < length; index++) {
        if (lower(text[index]) != lower(name[index])) {
            return NULL;
        }
    }
    return text + length;
}

/** Reads a month's name, 0 for none. */
static long month_named(const char *text) {
    for (long month = 1; month <= 12; month++) {
        if (after_name(text, &MONTHS[(month - 1) * MONTH_LETTERS], MONTH_LETTERS) != NULL) {
            return month;
        }
    }
    return 0;
}

/**
 * Reads `text` by `form`, whose letters `Y`, `n`, `D`, `h`, `m` and `s` each stand for one digit of their member, `N`
 * for the month's name, and any other character for itself; the text after it, or NULL when it does not fit.
 */
static const char *read_form(const char *text, const char *form, civil_time *time) {
    for (; *form != '\0'; form++) {
        long *member = member_of(time, *form);
        if (*form == 'N') {
            time->month = month_named(text);
            if (time->month == 0) {
                return NULL;
            }
            text += MONTH_LETTERS;
        } else if (member != NULL && is_digit(*text)) {
            *member = *member * 10 + (*text++ - '0');
        } else if (member == NULL && *text == *form) {
            text++;
        } else {
            return NULL;
        }
    }
    return text;
}

static long days_in_month(long year, long month) {
    static const long DAYS[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int is_leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    return month == 2 && is_leap ? 29 : DAYS[month - 1];
}

/** Whether the time is one the calendar has, a leap second among them. */
static int is_real(const civil_time *time) {
    return time->month >= 1 && time->month <= 12 && time->day >= 1 &&
           time->day <= days_in_month(time->year, time->month) && time->hour <= 23 && time->minute <= 59 &&
           time->second <= 60;
}

/** Days from 1970-01-01 to the date, by Howard Hinnant's days_from_civil, for a year from 0 on. */
static long days_from_civil(long year, long month, long day) {
    long shifted = month <= 2 ? year - 1 : year;
    long era = (shifted >= 0 ? shifted : shifted - 399) / 400;
    long year_of_era = shifted - era * 400;
    long day_of_year = (153 * (month > 2 ? month - 3 : month + 9) + 2) / 5 + day - 1;
    long day_of_era = year_of_era * 365 + year_of_era / 4 - year_of_era / 100 + day_of_year;
    return era * 146097 + day_of_era - 719468;
}

static double milliseconds_of(const civil_time *time) {
    return (double)days_from_civil(time->year, time->month, time->day) * MILLISECONDS_PER_DAY +
           (double)time->hour * MILLISECONDS_PER_HOUR + (double)time->minute * MILLISECONDS_PER_MINUTE +
           (double)time->second * MILLISECONDS_PER_SECOND;
}

static const char *after_spaces(const char *text) {
    while (*text == ' ' || *text == '\t') {
        text++;
    }
    return text;
}

/** The text after the day's name and the comma behind it. */
static const char *after_day_name(const char *text) {
    text = after_spaces(text);
    while (lower(*text) >= 'a' && lower(*text) <= 'z') {
        text++;
    }
    return *text == ',' ? text + 1 : text;
}

/** Whether the text names UTC and nothing more, in one of the ways servers write it. */
static int is_utc(const char *text) {
    static const char *const ZONES[] = {" GMT", " UTC", " +0000", " -0000"};
    for (size_t index = 0; index < sizeof ZONES / sizeof ZONES[0]; index++) {
        const char *rest = after_name(text, ZONES[index], strlen(ZONES[index]));
        if (rest != NULL && *after_spaces(rest) == '\0') {
            return 1;
        }
    }
    return 0;
}

/** A form of an HTTP date after the day's name, whether a zone follows it and whether its year has two digits. */
typedef struct date_form {
    const char *form;
    int has_zone;
    int has_short_year;
} date_form;

int vendor_time_read_http_date(const char *text, double *milliseconds) {
    static const date_form FORMS[] = {{" DD-N-YY hh:mm:ss", 1, 1},
                                      {" DD N YYYY hh:mm:ss", 1, 0},
                                      {" N DD hh:mm:ss YYYY", 0, 0},
                                      {" N  D hh:mm:ss YYYY", 0, 0}};
    const char *date = after_day_name(text);
    for (size_t index = 0; index < sizeof FORMS / sizeof FORMS[0]; index++) {
        civil_time time = {0, 0, 0, 0, 0, 0};
        const char *rest = read_form(date, FORMS[index].form, &time);
        if (rest == NULL || !(FORMS[index].has_zone ? is_utc(rest) : *after_spaces(rest) == '\0')) {
            continue;
        }
        if (FORMS[index].has_short_year) {
            time.year += time.year < FIRST_YEAR_OF_THE_1900S ? 2000 : 1900;
        }
        if (is_real(&time)) {
            *milliseconds = milliseconds_of(&time);
            return 1;
        }
    }
    return 0;
}

/** Reads `(.[0-9]+)?` at `*text`, moved past it, 0 for none. */
static double read_fraction(const char **text) {
    double fraction = 0;
    double scale = 1;
    if (**text == '.' && is_digit((*text)[1])) {
        for ((*text)++; is_digit(**text); (*text)++) {
            scale /= 10;
            fraction += (**text - '0') * scale;
        }
    }
    return fraction;
}

/** Reads `[0-9]+(.[0-9]+)?` at `*text`, moved past it; 0 when there is no digit. */
static int read_number(const char **text, double *number) {
    *number = 0;
    if (!is_digit(**text)) {
        return 0;
    }
    for (; is_digit(**text); (*text)++) {
        *number = *number * 10 + (**text - '0');
    }
    *number += read_fraction(text);
    return 1;
}

/** The next whole millisecond, so no wait is read short, less what a double adds to a decimal fraction. */
static double whole(double milliseconds) {
    return ceil(milliseconds - 0.000001);
}

/** Reads `Z` or an offset such as `+01:00` to the text's end. */
static int read_offset(const char *text, double *milliseconds) {
    civil_time offset = {0, 0, 0, 0, 0, 0};
    *milliseconds = 0;
    if (strcmp(text, "Z") == 0) {
        return 1;
    }
    const char *rest = *text == '+' || *text == '-' ? read_form(text + 1, "hh:mm", &offset) : NULL;
    if (rest == NULL || *rest != '\0' || offset.hour > 23 || offset.minute > 59) {
        return 0;
    }
    *milliseconds = (double)offset.hour * MILLISECONDS_PER_HOUR + (double)offset.minute * MILLISECONDS_PER_MINUTE;
    *milliseconds = *text == '-' ? -*milliseconds : *milliseconds;
    return 1;
}

int vendor_time_read_rfc3339(const char *text, double *milliseconds) {
    civil_time time = {0, 0, 0, 0, 0, 0};
    double offset = 0;
    const char *rest = read_form(text, "YYYY-nn-DDThh:mm:ss", &time);
    if (rest == NULL) {
        return 0;
    }
    double fraction = read_fraction(&rest);
    if (!read_offset(rest, &offset) || !is_real(&time)) {
        return 0;
    }
    *milliseconds = milliseconds_of(&time) + whole(fraction * MILLISECONDS_PER_SECOND) - offset;
    return 1;
}

/** The milliseconds of the unit at `*text`, moved past it; 0 for no unit known. */
static double read_unit(const char **text) {
    static const struct {
        const char *name;
        double milliseconds;
    } UNITS[] = {{"ms", 1},
                 {"d", MILLISECONDS_PER_DAY},
                 {"h", MILLISECONDS_PER_HOUR},
                 {"m", MILLISECONDS_PER_MINUTE},
                 {"s", MILLISECONDS_PER_SECOND}};
    for (size_t index = 0; index < sizeof UNITS / sizeof UNITS[0]; index++) {
        size_t length = strlen(UNITS[index].name);
        if (strncmp(*text, UNITS[index].name, length) == 0) {
            *text += length;
            return UNITS[index].milliseconds;
        }
    }
    return 0;
}

int vendor_time_read_duration(const char *text, double *milliseconds) {
    double total = 0;
    do {
        double number = 0;
        if (!read_number(&text, &number)) {
            return 0;
        }
        double unit = read_unit(&text);
        if (unit == 0) {
            return 0;
        }
        total += number * unit;
    } while (*text != '\0');
    *milliseconds = whole(total);
    return 1;
}

int vendor_time_read_milliseconds(const char *text, double *milliseconds) {
    double number = 0;
    if (!read_number(&text, &number) || *text != '\0') {
        return 0;
    }
    *milliseconds = whole(number);
    return 1;
}

double vendor_time_next_month(double now) {
    double day = floor(now / MILLISECONDS_PER_DAY);
    long year = 1970 + (long)(day / 366);
    while ((double)days_from_civil(year + 1, 1, 1) <= day) {
        year++;
    }
    long month = 1;
    while (month <= 12 && (double)(days_from_civil(year, month, 1)) <= day) {
        month++;
    }
    return (double)days_from_civil(month > 12 ? year + 1 : year, month > 12 ? 1 : month, 1) * MILLISECONDS_PER_DAY;
}
