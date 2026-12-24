#include "catalog.h"

#include <string.h>

#include "spisor/allocation.h"
#include "text.h"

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
    answer->provider = CATALOG_CONNECTOR_NAME;
    answer->models = models;
    answer->model_count = count;
    answer->storage = models;
    return SPISOR_OK;
}

void catalog_release(forebay_connector_models_answer *answer) {
    free_models(answer->storage, answer->model_count);
    uint32_t size = answer->size;
    memset(answer, 0, sizeof *answer);
    answer->size = size;
}
