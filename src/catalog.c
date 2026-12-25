#include "catalog.h"

#include <string.h>

#include "named_headers.h"
#include "spisor/allocation.h"
#include "text.h"
#include "upstream_request.h"

static size_t usable_model_count(const provider_list *providers) {
    size_t count = 0;
    for (size_t index = 0; index < providers->count; index++) {
        count += providers->items[index].problem == NULL ? providers->items[index].model_count : 0;
    }
    return count;
}

static void free_models(forebay_catalog_model *models, size_t count) {
    for (size_t index = 0; index < count; index++) {
        spisor_memory_release((char *)models[index].id);
        spisor_memory_release((char *)models[index].name);
    }
    spisor_memory_release(models);
}

static int has_label(const provider *item) {
    return item->label != NULL && item->label[0] != '\0';
}

static int fill_model(const provider *item, const provider_model *model, forebay_catalog_model *entry) {
    entry->id = text_joined(item->id, "/", model->id, NULL);
    entry->name = text_joined(has_label(item) ? item->label : item->id, " / ", model->id, NULL);
    entry->has_context = model->sizes.context != 0;
    entry->context = model->sizes.context;
    entry->has_output = model->sizes.output != 0;
    entry->output = model->sizes.output;
    return entry->id != NULL && entry->name != NULL;
}

static int fill_models(const provider_list *providers, forebay_catalog_model *models) {
    size_t filled = 0;
    for (size_t index = 0; index < providers->count; index++) {
        const provider *item = &providers->items[index];
        for (size_t model = 0; item->problem == NULL && model < item->model_count; model++) {
            if (!fill_model(item, &item->models[model], &models[filled++])) {
                return 0;
            }
        }
    }
    return 1;
}

static void free_asked_headers(const char *const *names, size_t count) {
    for (size_t index = 0; index < count; index++) {
        spisor_memory_release((char *)names[index]);
    }
    spisor_memory_release((void *)names);
}

static size_t most_asked_headers(const provider_list *providers) {
    size_t count = 0;
    for (size_t index = 0; index < providers->count; index++) {
        const provider *item = &providers->items[index];
        count += item->problem == NULL ? 1 + named_headers_asked_count(item->headers) : 0;
    }
    return count;
}

static int is_listed(const char *const *names, size_t count, const char *name) {
    for (size_t index = 0; index < count; index++) {
        if (text_equals_ignoring_case(names[index], name)) {
            return 1;
        }
    }
    return 0;
}

/** Adds the name in lower case unless it is listed; 0 out of memory. */
static int add_asked_header(const char *name, const char **names, size_t *count) {
    if (is_listed(names, *count, name)) {
        return 1;
    }
    char *copy = text_joined(name, NULL);
    if (copy == NULL) {
        return 0;
    }
    text_make_lower_case(copy);
    names[(*count)++] = copy;
    return 1;
}

/** Adds each header the provider's requests take from the client, by its format or its setting; 0 out of memory. */
static int add_asked_headers(const provider *item, const char **names, size_t *count) {
    if (item->problem != NULL) {
        return 1;
    }
    const char *format_asks = upstream_client_header(item);
    int is_added = format_asks == NULL || add_asked_header(format_asks, names, count);
    size_t asked = named_headers_asked_count(item->headers);
    for (size_t index = 0; is_added && index < asked; index++) {
        is_added = add_asked_header(named_headers_asked(item->headers, index), names, count);
    }
    return is_added;
}

static int fill_asked_headers(const provider_list *providers, forebay_connector_models_answer *answer) {
    size_t most = most_asked_headers(providers);
    size_t count = 0;
    const char **names = most == 0 ? NULL : spisor_memory_allocate_zeroed(most, sizeof *names);
    int is_filled = most == 0 || names != NULL;
    for (size_t index = 0; is_filled && most > 0 && index < providers->count; index++) {
        is_filled = add_asked_headers(&providers->items[index], names, &count);
    }
    if (!is_filled) {
        free_asked_headers(names, count);
        return 0;
    }
    answer->asked_headers = names;
    answer->asked_header_count = count;
    return 1;
}

spisor_status catalog_fill(const provider_list *providers, forebay_connector_models_answer *answer) {
    size_t count = usable_model_count(providers);
    forebay_catalog_model *models = NULL;
    if (count > 0) {
        models = spisor_memory_allocate_zeroed(count, sizeof *models);
        if (models == NULL || !fill_models(providers, models)) {
            free_models(models, models == NULL ? 0 : count);
            return SPISOR_OUT_OF_MEMORY;
        }
    }
    if (!fill_asked_headers(providers, answer)) {
        free_models(models, count);
        return SPISOR_OUT_OF_MEMORY;
    }
    answer->provider = CATALOG_CONNECTOR_NAME;
    answer->models = models;
    answer->model_count = count;
    answer->storage = models;
    return SPISOR_OK;
}

void catalog_release(forebay_connector_models_answer *answer) {
    free_models(answer->storage, answer->model_count);
    free_asked_headers(answer->asked_headers, answer->asked_header_count);
    uint32_t size = answer->size;
    memset(answer, 0, sizeof *answer);
    answer->size = size;
}
