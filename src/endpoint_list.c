#include "endpoint_list.h"

#include <string.h>

#include "endpoint_rules.h"
#include "spisor/allocation.h"

static const char *const ENDPOINT_MEMBERS[] = {"id",      "label",   "baseUrl", "format",  "dialect",  "service",
                                                "headers", "context", "output",  "efforts", "sampling", "models",
                                                NULL};
static const char *const MODEL_MEMBERS[] = {"id", "context", "output", "efforts", "sampling", NULL};

/** The record's first member that is none of `known`, which ends with NULL; NULL when there is none. */
static const char *unknown_member_of(const spisor_value *record, const char *const *known) {
    for (size_t index = 0; record->kind == SPISOR_VALUE_RECORD && index < record->count; index++) {
        const char *const *at = known;
        while (*at != NULL && strcmp(*at, record->entries[index].key) != 0) {
            at++;
        }
        if (*at == NULL) {
            return record->entries[index].key;
        }
    }
    return NULL;
}

static const char *text_of(const spisor_value *value) {
    return value != NULL && value->kind == SPISOR_VALUE_TEXT ? value->text : NULL;
}

static const char *text_member(const spisor_value *record, const char *key) {
    return text_of(spisor_value_member(record, key, strlen(key)));
}

/** The size `record` names under `key`, 0 when it names none, `wrong_member` kept when it is no size. */
static uint64_t read_size(const spisor_value *record, const char *key, const char **wrong_member) {
    const spisor_value *size = spisor_value_member(record, key, strlen(key));
    if (size == NULL) {
        return 0;
    }
    if (size->kind == SPISOR_VALUE_NUMBER && size->number >= 1 && size->number <= ENDPOINT_MOST_TOKENS &&
        size->number == (double)(uint64_t)size->number) {
        return (uint64_t)size->number;
    }
    *wrong_member = *wrong_member == NULL ? key : *wrong_member;
    return 0;
}

static endpoint_sizes read_sizes(const spisor_value *record) {
    endpoint_sizes sizes = {0, 0, NULL};
    sizes.context = read_size(record, "context", &sizes.wrong_member);
    sizes.output = read_size(record, "output", &sizes.wrong_member);
    return sizes;
}

static effort_list read_efforts(const spisor_value *record) {
    return effort_list_read(spisor_value_member(record, "efforts", strlen("efforts")));
}

/** What the record's `sampling` says, `fallback` for one that has none. */
static sampling_word read_sampling(const spisor_value *record, sampling_word fallback) {
    const spisor_value *sampling = spisor_value_member(record, "sampling", strlen("sampling"));
    if (sampling == NULL) {
        return fallback;
    }
    int is_word = sampling->kind == SPISOR_VALUE_BOOLEAN;
    const sampling_word word = {is_word && sampling->boolean, 1, !is_word};
    return word;
}

/** Reads a model written as its id alone or as a record of its id and what counts for it, the endpoint's else. */
static endpoint_model read_model(const spisor_value *value, const endpoint *item) {
    endpoint_model model = {value->kind == SPISOR_VALUE_TEXT ? value->text : text_member(value, "id"),
                            read_sizes(value), read_efforts(value),
                            read_sampling(value, item->sampling), unknown_member_of(value, MODEL_MEMBERS)};
    model.sizes.context = model.sizes.context == 0 ? item->sizes.context : model.sizes.context;
    model.sizes.output = model.sizes.output == 0 ? item->sizes.output : model.sizes.output;
    model.efforts = model.efforts.is_stated ? model.efforts : item->efforts;
    return model;
}

static int read_models(const spisor_value *models, endpoint *item) {
    if (models == NULL || models->kind != SPISOR_VALUE_LIST || models->count == 0) {
        return 1;
    }
    item->models = spisor_memory_allocate_zeroed(models->count, sizeof *item->models);
    if (item->models == NULL) {
        return 0;
    }
    item->model_count = models->count;
    for (size_t index = 0; index < models->count; index++) {
        item->models[index] = read_model(&models->items[index], item);
    }
    return 1;
}

/** An endpoint it cannot be told of fails the whole list, since none may pass for a safe one. */
static spisor_status read_clear_note(const runtime_http *http, endpoint *item, spisor_refusal *refusal) {
    spisor_status status = item->base_url == NULL
                               ? SPISOR_NONE
                               : http->clear_note(http->context, item->base_url, &item->clear_note, NULL);
    if (status == SPISOR_OK || status == SPISOR_NONE) {
        return SPISOR_OK;
    }
    return spisor_refuse(refusal, "the host cannot tell which endpoints are reached in clear", NULL);
}

static int read_endpoint(const spisor_value *value, endpoint *item) {
    item->id = text_member(value, "id");
    item->label = text_member(value, "label");
    item->base_url = text_member(value, "baseUrl");
    item->format_name = text_member(value, "format");
    item->format = wire_format_named(item->format_name);
    item->dialect = text_member(value, "dialect");
    item->service = text_member(value, "service");
    item->headers = spisor_value_member(value, "headers", strlen("headers"));
    item->sizes = read_sizes(value);
    item->efforts = read_efforts(value);
    item->efforts.is_stated = item->efforts.levels != 0;
    item->sampling = read_sampling(value, item->sampling);
    item->unknown_member = unknown_member_of(value, ENDPOINT_MEMBERS);
    return read_models(spisor_value_member(value, "models", strlen("models")), item);
}

static spisor_status read_items(const runtime_http *http, const spisor_value *values, endpoint_list *list,
                                spisor_refusal *refusal) {
    if (values->count == 0) {
        return SPISOR_OK;
    }
    list->items = spisor_memory_allocate_zeroed(values->count, sizeof *list->items);
    if (list->items == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    list->count = values->count;
    spisor_status status = SPISOR_OK;
    for (size_t index = 0; status == SPISOR_OK && index < list->count; index++) {
        endpoint *item = &list->items[index];
        status = read_endpoint(&values->items[index], item) ? read_clear_note(http, item, refusal)
                                                            : SPISOR_OUT_OF_MEMORY;
        if (status == SPISOR_OK && !endpoint_check(list, index, &item->problem)) {
            status = SPISOR_OUT_OF_MEMORY;
        }
    }
    return status;
}

spisor_status endpoint_list_read(const runtime_http *http, spisor_value_tree *setting, endpoint_list *list,
                                 spisor_refusal *refusal) {
    memset(list, 0, sizeof *list);
    list->setting = *setting;
    memset(setting, 0, sizeof *setting);
    spisor_status status = SPISOR_OK;
    if (list->setting.root.kind != SPISOR_VALUE_LIST) {
        status = spisor_refuse(refusal, "the endpoints setting of custom-provider must be a list",
                               "set it to a list of {id, label, baseUrl, format, models}, or to an empty list");
    } else {
        status = read_items(http, &list->setting.root, list, refusal);
    }
    if (status != SPISOR_OK) {
        endpoint_list_release(list);
    }
    return status;
}

void endpoint_list_release(endpoint_list *list) {
    for (size_t index = 0; index < list->count; index++) {
        spisor_memory_release(list->items[index].models);
        spisor_memory_release(list->items[index].problem);
    }
    spisor_memory_release(list->items);
    spisor_value_release(&list->setting);
    memset(list, 0, sizeof *list);
}
