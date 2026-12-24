#include "listed_models.h"

#include <string.h>

#include "provider_rules.h"
#include "spisor/allocation.h"
#include "text.h"

/** The most bytes shown of what a service calls a model. */
#define NAME_MOST 120

/** Where an answer has its models and each of them its members, a dot between the names of a member inside another. */
typedef struct list_shape {
    const char *list;
    const char *id;
    /** What an id begins with that a request leaves out. */
    const char *strip;
    const char *name;
    const char *context;
    const char *output;
    const char *efforts;
    /** Only the models whose member at `only` is `holds`, or a list with it, are for this. */
    const char *only;
    const spisor_value *holds;
} list_shape;

static const list_shape AS_OPENAI = {"data", "id", NULL, NULL, NULL, NULL, NULL, NULL, NULL};
static const list_shape AS_GEMINI = {"models", "name", "models/", "displayName", "inputTokenLimit",
                                     "outputTokenLimit", NULL, NULL, NULL};

static const spisor_value *member(const spisor_value *record, const char *key) {
    return record == NULL ? NULL : spisor_value_member(record, key, strlen(key));
}

static const char *text_of(const spisor_value *value) {
    return value != NULL && value->kind == SPISOR_VALUE_TEXT ? value->text : NULL;
}

static const spisor_value *at_path(const spisor_value *record, const char *path) {
    while (record != NULL && path != NULL) {
        size_t length = strcspn(path, ".");
        record = spisor_value_member(record, path, length);
        path = path[length] == '.' ? path + length + 1 : NULL;
    }
    return record;
}

static list_shape shape_of(const provider *item, const spisor_value *listed_at) {
    if (listed_at == NULL) {
        return item->format == wire_format_named("gemini") ? AS_GEMINI : AS_OPENAI;
    }
    const spisor_value *only = member(listed_at, "only");
    list_shape shape = {text_of(member(listed_at, "list")),    text_of(member(listed_at, "id")),
                        text_of(member(listed_at, "strip")),   text_of(member(listed_at, "name")),
                        text_of(member(listed_at, "context")), text_of(member(listed_at, "output")),
                        text_of(member(listed_at, "efforts")), text_of(member(only, "path")),
                        member(only, "holds")};
    return shape;
}

static int is_same(const spisor_value *left, const spisor_value *right) {
    if (left->kind != right->kind) {
        return 0;
    }
    return left->kind == SPISOR_VALUE_TEXT ? strcmp(left->text, right->text) == 0
                                           : left->kind == SPISOR_VALUE_BOOLEAN && left->boolean == right->boolean;
}

static int is_wanted(const list_shape *shape, const spisor_value *model) {
    if (shape->only == NULL) {
        return 1;
    }
    const spisor_value *found = at_path(model, shape->only);
    int is_wanted = found != NULL && is_same(found, shape->holds);
    for (size_t index = 0; found != NULL && !is_wanted && found->kind == SPISOR_VALUE_LIST && index < found->count; index++) {
        is_wanted = is_same(&found->items[index], shape->holds);
    }
    return is_wanted;
}

static const char *id_of(const list_shape *shape, const spisor_value *model) {
    const char *id = text_of(at_path(model, shape->id));
    size_t stripped = shape->strip == NULL ? 0 : strlen(shape->strip);
    return id != NULL && stripped > 0 && strncmp(id, shape->strip, stripped) == 0 ? id + stripped : id;
}

static int add_size(cJSON *record, const char *name, uint64_t size) {
    return size == 0 || cJSON_AddNumberToObject(record, name, (double)size) != NULL;
}

/** Adds the efforts a setting may name, those only the service has a word for left out; 0 out of memory. */
static int add_efforts(cJSON *record, const spisor_value *efforts) {
    cJSON *names = NULL;
    for (size_t place = 0; efforts != NULL && efforts->kind == SPISOR_VALUE_LIST && effort_name(place) != NULL; place++) {
        for (size_t index = 0; index < efforts->count; index++) {
            const char *name = text_of(&efforts->items[index]);
            if (name == NULL || strcmp(name, effort_name(place)) != 0) {
                continue;
            }
            names = names != NULL ? names : cJSON_AddArrayToObject(record, "efforts");
            cJSON *added = cJSON_CreateString(name);
            if (names == NULL || !cJSON_AddItemToArray(names, added)) {
                cJSON_Delete(added);
                return 0;
            }
            break;
        }
    }
    return 1;
}

/** The model as a setting has it: its id alone where the answer has no more of it; NULL out of memory. */
static cJSON *model_record(const list_shape *shape, const spisor_value *model, const char *id) {
    cJSON *record = cJSON_CreateObject();
    int whole = record != NULL && cJSON_AddStringToObject(record, "id", id) != NULL &&
                (shape->context == NULL || add_size(record, "context", provider_size_of(at_path(model, shape->context)))) &&
                (shape->output == NULL || add_size(record, "output", provider_size_of(at_path(model, shape->output)))) &&
                (shape->efforts == NULL || add_efforts(record, at_path(model, shape->efforts)));
    if (whole && cJSON_GetArraySize(record) > 1) {
        return record;
    }
    cJSON_Delete(record);
    return whole ? cJSON_CreateString(id) : NULL;
}

/** Adds the model with what the service calls it as plain text, nothing when that says no more than its id; 0 out of memory. */
static int add_named(model_choices *choices, cJSON *value, const char *id, const char *name) {
    char *plain = name == NULL ? NULL : text_plain(name, NAME_MOST);
    if (name != NULL && plain == NULL) {
        cJSON_Delete(value);
        return 0;
    }
    int says_more = plain != NULL && *plain != '\0' && strcmp(plain, id) != 0;
    int added = model_choices_add(choices, value, id, says_more ? plain : NULL);
    spisor_memory_release(plain);
    return added;
}

/** Whether a request can name the model and its user can pick it. */
static int is_usable(const provider *item, const char *id) {
    return id != NULL && strlen(id) <= MODEL_ID_MOST && text_is_visible(id) && provider_model_problem(item, id) == NULL;
}

int listed_models_add(const provider *item, const spisor_value *service, const spisor_value *listed_at,
                      const spisor_value *answer, const reading_time *time, model_choices *choices, size_t *added) {
    const list_shape shape = shape_of(item, listed_at);
    const spisor_value *models = at_path(answer, shape.list);
    *added = 0;
    for (size_t index = 0; models != NULL && models->kind == SPISOR_VALUE_LIST && index < models->count; index++) {
        const spisor_value *model = &models->items[index];
        const char *id = id_of(&shape, model);
        service_model known;
        if (time->now() >= time->until) {
            choices->is_cut = 1;
            return 1;
        }
        if (!is_usable(item, id) || !is_wanted(&shape, model) || model_choice_of(choices, id) != NULL) {
            continue;
        }
        if (choices->count == MODEL_CHOICES_MOST) {
            choices->is_cut = 1;
            return 1;
        }
        cJSON *value = service_model_named(service, id, &known) ? cJSON_CreateString(id) : model_record(&shape, model, id);
        if (!add_named(choices, value, id, shape.name == NULL ? NULL : text_of(at_path(model, shape.name)))) {
            return 0;
        }
        ++*added;
    }
    return 1;
}

static int is_marked(const spisor_value *model) {
    return member(model, "marked") != NULL;
}

int known_models_add(const spisor_value *service, model_choices *choices) {
    const spisor_value *models = member(service, "models");
    for (size_t index = 0; models != NULL && index < models->count; index++) {
        const char *id = text_of(member(&models->items[index], "id"));
        if (model_choice_of(choices, id) == NULL && !model_choices_add(choices, cJSON_CreateString(id), id, NULL)) {
            return 0;
        }
    }
    return known_models_mark(service, choices);
}

int known_models_mark(const spisor_value *service, model_choices *choices) {
    const spisor_value *models = member(service, "models");
    for (size_t index = models == NULL ? 0 : models->count; index > 0; index--) {
        const spisor_value *model = &models->items[index - 1];
        cJSON *choice = is_marked(model) ? model_choice_of(choices, text_of(member(model, "id"))) : NULL;
        if (choice != NULL && cJSON_AddTrueToObject(choice, "marked") == NULL) {
            return 0;
        }
        if (choice != NULL) {
            cJSON_InsertItemInArray(choices->list, 0, cJSON_DetachItemViaPointer(choices->list, choice));
        }
    }
    return 1;
}
