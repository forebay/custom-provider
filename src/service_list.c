#include "service_list.h"

#include <string.h>

#include "cJSON.h"
#include "spisor/allocation.h"
#include "spisor/definition.h"
#include "spisor/json_value.h"

struct service_list {
    spisor_value_tree tree;
};

static const spisor_value *member(const spisor_value *record, const char *key) {
    return record == NULL ? NULL : spisor_value_member(record, key, strlen(key));
}

static const char *text_member(const spisor_value *record, const char *key) {
    const spisor_value *value = member(record, key);
    return value != NULL && value->kind == SPISOR_VALUE_TEXT ? value->text : NULL;
}

/** The record of `list` whose `id` is the text; NULL when there is none. */
static const spisor_value *with_id(const spisor_value *list, const char *id) {
    for (size_t index = 0; id != NULL && list != NULL && list->kind == SPISOR_VALUE_LIST && index < list->count; index++) {
        const char *own = text_member(&list->items[index], "id");
        if (own != NULL && strcmp(own, id) == 0) {
            return &list->items[index];
        }
    }
    return NULL;
}

spisor_status service_list_open(const char *text, service_list **list) {
    service_list *opened = spisor_memory_allocate_zeroed(1, sizeof *opened);
    if (opened == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    opened->tree.size = (uint32_t)sizeof opened->tree;
    cJSON *parsed = cJSON_Parse(text);
    spisor_status status = parsed == NULL ? SPISOR_MALFORMED : spisor_value_of_json(parsed, &opened->tree);
    cJSON_Delete(parsed);
    if (status != SPISOR_OK) {
        service_list_free(opened);
        return status;
    }
    *list = opened;
    return SPISOR_OK;
}

void service_list_free(service_list *list) {
    if (list != NULL) {
        spisor_value_release(&list->tree);
        spisor_memory_release(list);
    }
}

size_t service_count(const service_list *list) {
    const spisor_value *entries = list == NULL ? NULL : member(&list->tree.root, "ready");
    return entries != NULL && entries->kind == SPISOR_VALUE_LIST ? entries->count : 0;
}

const spisor_value *service_at(const service_list *list, size_t index) {
    return &member(&list->tree.root, "ready")->items[index];
}

const spisor_value *service_named(const service_list *list, const char *id) {
    return list == NULL ? NULL : with_id(member(&list->tree.root, "ready"), id);
}

int service_model_named(const spisor_value *service, const char *model, service_model *known) {
    const spisor_value *listed = with_id(member(service, "models"), model);
    memset(known, 0, sizeof *known);
    if (listed == NULL) {
        return 0;
    }
    known->sizes = endpoint_sizes_read(listed);
    known->efforts = effort_list_read(member(listed, "efforts"));
    return 1;
}

const char *service_accounts_warning(const spisor_value *service) {
    return text_member(member(service, "accounts"), "said");
}

const char *service_address(const spisor_value *service) {
    return text_member(member(service, "input"), "baseUrl");
}

int service_checks_keys(const spisor_value *service) {
    const spisor_value *checks = member(member(service, "modelsAt"), "checksKey");
    return checks != NULL && checks->kind == SPISOR_VALUE_BOOLEAN && checks->boolean;
}

const char *service_silent_advice(const spisor_value *service) {
    return text_member(service, "whenSilent");
}

int service_takes_no_key(const spisor_value *service) {
    const spisor_value *without = member(service, "withoutInputs");
    for (size_t index = 0; without != NULL && without->kind == SPISOR_VALUE_LIST && index < without->count; index++) {
        const spisor_value *name = &without->items[index];
        if (name->kind == SPISOR_VALUE_TEXT && strcmp(name->text, "key") == 0) {
            return 1;
        }
    }
    return 0;
}
