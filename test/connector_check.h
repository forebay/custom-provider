#ifndef CUSTOM_CONNECTOR_TEST_CONNECTOR_CHECK_H
#define CUSTOM_CONNECTOR_TEST_CONNECTOR_CHECK_H

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"

static int check_failures = 0;

static inline void check_fail(const char *label, const char *format, ...) {
    va_list values;
    va_start(values, format);
    fprintf(stderr, "FAIL %s: ", label);
    vfprintf(stderr, format, values);
    fputc('\n', stderr);
    va_end(values);
    check_failures++;
}

#define CHECK(condition)                                                     \
    do {                                                                     \
        if (!(condition)) {                                                  \
            check_fail(__FILE__, "line %d: %s", __LINE__, #condition);      \
        }                                                                    \
    } while (0)

/** Whether two JSON values are equal: records ignoring member order, numbers within 1e-9. */
static inline int json_equal(const cJSON *first, const cJSON *second) {
    if (first == NULL || second == NULL) {
        return first == second;
    }
    if (cJSON_IsNumber(first) && cJSON_IsNumber(second)) {
        return fabs(first->valuedouble - second->valuedouble) < 1e-9;
    }
    if ((first->type & 0xFF) != (second->type & 0xFF)) {
        return 0;
    }
    if (cJSON_IsString(first)) {
        return strcmp(first->valuestring, second->valuestring) == 0;
    }
    if (cJSON_IsArray(first)) {
        if (cJSON_GetArraySize(first) != cJSON_GetArraySize(second)) {
            return 0;
        }
        for (const cJSON *a = first->child, *b = second->child; a != NULL; a = a->next, b = b->next) {
            if (!json_equal(a, b)) {
                return 0;
            }
        }
        return 1;
    }
    if (cJSON_IsObject(first)) {
        if (cJSON_GetArraySize(first) != cJSON_GetArraySize(second)) {
            return 0;
        }
        const cJSON *member;
        cJSON_ArrayForEach(member, first) {
            if (!json_equal(member, cJSON_GetObjectItemCaseSensitive(second, member->string))) {
                return 0;
            }
        }
        return 1;
    }
    return 1;
}

/** The whole file as a NUL terminated string, freed with free, or NULL when it cannot be read. */
static inline char *check_read_text(const char *path) {
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        return NULL;
    }
    fseek(file, 0, SEEK_END);
    long length = ftell(file);
    fseek(file, 0, SEEK_SET);
    char *text = length < 0 ? NULL : malloc((size_t)length + 1);
    if (text != NULL) {
        size_t read = fread(text, 1, (size_t)length, file);
        text[read] = '\0';
    }
    fclose(file);
    return text;
}

static inline int check_summary(const char *name) {
    if (check_failures != 0) {
        fprintf(stderr, "%s: %d failure(s)\n", name, check_failures);
        return 1;
    }
    printf("%s: passed\n", name);
    return 0;
}

#endif
