#include "takeover.h"

#include <string.h>

#include "directory_tree.h"
#include "provider_keys.h"
#include "secret_backend.h"
#include "secret_file.h"
#include "secrets.h"
#include "spisor/allocation.h"
#include "spisor/file.h"
#include "spisor/json_file.h"
#include "spisor/json_write.h"
#include "text.h"

#define OLD_ID "custom-provider"
#define NEW_ID "custom-connector"
#define OLD_SECRETS "spisor/" OLD_ID "/"
#define OLD_PREFIX "endpoint."
#define NEW_PREFIX "provider."

static const char *const PROXIES[] = {"claude-code-proxy", "opencode-proxy"};

static int say(FILE *told, const char *step, const char *what, int is_done) {
    fprintf(told, "%s: %s %s\n", is_done ? "done" : "FAILED", step, what);
    return is_done;
}

/** The name under the new words, freed by the caller; NULL out of memory. */
static char *renamed(const char *name) {
    size_t length = strlen(OLD_PREFIX);
    return strncmp(name, OLD_PREFIX, length) == 0 ? text_joined(NEW_PREFIX, name + length, NULL) : text_joined(name, NULL);
}

/** The object a file holds; NULL with `*is_there` 0 for no file, and 1 for one that is no object. */
static cJSON *object_in(const char *path, int *is_there) {
    spisor_json_file_state state;
    cJSON *tree = spisor_read_json_file(path, &state);
    *is_there = state != SPISOR_JSON_FILE_ABSENT;
    if (tree != NULL && !cJSON_IsObject(tree)) {
        cJSON_Delete(tree);
        tree = NULL;
    }
    return tree;
}

static int write_object(const char *path, const cJSON *tree) {
    char *text = spisor_json_stringify_pretty(tree);
    int is_written = text != NULL && spisor_replace_file(path, (const uint8_t *)text, strlen(text)) == SPISOR_OK;
    spisor_memory_release(text);
    return is_written;
}

static int rename_member(cJSON *object, const char *from, const char *to) {
    cJSON *member = cJSON_GetObjectItemCaseSensitive(object, from);
    if (member == NULL || cJSON_GetObjectItemCaseSensitive(object, to) != NULL) {
        return 0;
    }
    return cJSON_AddItemToObject(object, to, cJSON_DetachItemViaPointer(object, member));
}

static int copy_file(const char *from, const char *to) {
    size_t length = 0;
    spisor_read_outcome outcome;
    uint8_t *bytes = spisor_read_file_reporting(from, &length, &outcome);
    int is_copied = bytes != NULL && spisor_replace_file(to, bytes, length) == SPISOR_OK;
    spisor_memory_release(bytes);
    return is_copied;
}

/** The plugin's settings, whose `endpoints` are `providers` now. */
static int take_settings(const char *from, const char *to, FILE *told) {
    int is_there = 0;
    cJSON *settings = object_in(from, &is_there);
    if (!is_there || spisor_probe_file(to) != SPISOR_FILE_MISSING) {
        cJSON_Delete(settings);
        return 1;
    }
    if (settings != NULL) {
        rename_member(settings, "endpoints", "providers");
    }
    int is_taken = settings != NULL && write_object(to, settings);
    cJSON_Delete(settings);
    return say(told, "settings", to, is_taken);
}

static int take_account_file(const char *from, const char *to, const char *name, FILE *told) {
    char *new_name = renamed(name);
    char *source = text_joined(from, "/", name, NULL);
    char *target = new_name == NULL ? NULL : text_joined(to, "/", new_name, NULL);
    int is_known = source != NULL && target != NULL;
    int is_taken = is_known;
    if (is_known && spisor_probe_file(target) == SPISOR_FILE_MISSING) {
        is_taken = say(told, "accounts", target, copy_file(source, target));
    }
    spisor_memory_release(target);
    spisor_memory_release(source);
    spisor_memory_release(new_name);
    return is_taken;
}

static int is_kept(const runtime_directory_entry *entry) {
    size_t length = strlen(entry->name);
    return entry->is_file && !(length > 5 && strcmp(entry->name + length - 5, ".lock") == 0);
}

static int take_accounts(const char *from, const char *to, FILE *told) {
    runtime_directory_listing listing = {NULL, 0};
    int is_taken = runtime_list_directory(from, &listing) == SPISOR_OK;
    if (!is_taken) {
        say(told, "accounts", from, 0);
    }
    if (listing.count > 0) {
        is_taken = spisor_make_directories(to) == SPISOR_OK;
    }
    for (size_t index = 0; index < listing.count; index++) {
        if (is_kept(&listing.entries[index])) {
            is_taken = take_account_file(from, to, listing.entries[index].name, told) && is_taken;
        }
    }
    runtime_free_directory_listing(&listing);
    return is_taken;
}

static int take_folder(const char *portable, FILE *told) {
    char *from = text_joined(portable, "/plugins/" OLD_ID "/config.json", NULL);
    char *to = text_joined(portable, "/plugins/" NEW_ID "/config.json", NULL);
    char *folder = text_joined(portable, "/plugins/" NEW_ID, NULL);
    char *accounts_from = text_joined(portable, "/plugins/" OLD_ID "/accounts", NULL);
    char *accounts_to = text_joined(portable, "/plugins/" NEW_ID "/accounts", NULL);
    int is_taken = from != NULL && to != NULL && folder != NULL && accounts_from != NULL && accounts_to != NULL;
    if (is_taken && spisor_probe_file(from) == SPISOR_FILE_PRESENT) {
        is_taken = spisor_make_directories(folder) == SPISOR_OK && take_settings(from, to, told);
    }
    is_taken = is_taken && take_accounts(accounts_from, accounts_to, told);
    spisor_memory_release(accounts_to);
    spisor_memory_release(accounts_from);
    spisor_memory_release(folder);
    spisor_memory_release(to);
    spisor_memory_release(from);
    return is_taken;
}

/** Copies the member of the earlier id beside itself; 1 when it was added. */
static int add_beside(cJSON *object) {
    const cJSON *old = cJSON_GetObjectItemCaseSensitive(object, OLD_ID);
    return old != NULL && cJSON_GetObjectItemCaseSensitive(object, NEW_ID) == NULL &&
           cJSON_AddItemToObject(object, NEW_ID, cJSON_Duplicate(old, 1));
}

/** The ecosystem settings of a folder: whether the plugin is on, and what is remembered of its settings. */
static int take_switch(const char *folder, FILE *told) {
    char *path = text_joined(folder, "/settings.json", NULL);
    int is_there = 0;
    cJSON *settings = path == NULL ? NULL : object_in(path, &is_there);
    int is_changed = add_beside(cJSON_GetObjectItemCaseSensitive(settings, "plugins"));
    is_changed = add_beside(cJSON_GetObjectItemCaseSensitive(settings, "remembered")) || is_changed;
    int is_taken = path != NULL && (!is_there || settings != NULL);
    if (!is_taken || is_changed) {
        is_taken = say(told, "switches", path == NULL ? folder : path, is_taken && write_object(path, settings));
    }
    cJSON_Delete(settings);
    spisor_memory_release(path);
    return is_taken;
}

/** Has each target of the map that names the earlier provider name the new one; the number of those. */
static size_t rename_targets(cJSON *map) {
    size_t count = 0;
    cJSON *slot = NULL;
    cJSON_ArrayForEach(slot, map) {
        cJSON *target = NULL;
        cJSON_ArrayForEach(target, slot) {
            const char *provider = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(target, "provider"));
            if (provider != NULL && strcmp(provider, OLD_ID) == 0 &&
                cJSON_ReplaceItemInObjectCaseSensitive(target, "provider", cJSON_CreateString(NEW_ID))) {
                count++;
            }
        }
    }
    return count;
}

/** The one file changed in place, so it is kept beside itself first. */
static int take_chosen_models(const char *path, FILE *told) {
    int is_there = 0;
    cJSON *settings = object_in(path, &is_there);
    cJSON *map = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(settings, "routing"), "modelMap");
    char *before = text_joined(path, ".before-" NEW_ID, NULL);
    int is_taken = before != NULL && (!is_there || settings != NULL);
    if (is_taken && rename_targets(map) > 0) {
        is_taken = copy_file(path, before) && write_object(path, settings);
        say(told, "chosen models", path, is_taken);
    } else if (!is_taken) {
        say(told, "chosen models", path, 0);
    }
    spisor_memory_release(before);
    cJSON_Delete(settings);
    return is_taken;
}

static int take_models_in(const char *folder, const char *before, const char *after, FILE *told) {
    int is_taken = 1;
    for (size_t index = 0; index < sizeof PROXIES / sizeof PROXIES[0]; index++) {
        char *path = text_joined(folder, before, PROXIES[index], after, NULL);
        is_taken = path != NULL && take_chosen_models(path, told) && is_taken;
        spisor_memory_release(path);
    }
    return is_taken;
}

/** Whether the secret is there under the new name as it was under the earlier one, and stays there. */
static int take_secret(const runtime_secret_places *places, const char *name, FILE *told) {
    char *old_value = NULL;
    char *new_value = NULL;
    char *new_name = renamed(name);
    runtime_secret_location location;
    spisor_refusal refusal = SPISOR_INIT(spisor_refusal);
    spisor_status status = new_name == NULL ? SPISOR_OUT_OF_MEMORY : runtime_get_secret(places, OLD_ID, name, &old_value, &refusal);
    int is_kept_already = status == SPISOR_OK && runtime_get_secret(places, NEW_ID, new_name, &new_value, &refusal) == SPISOR_OK;
    if (status == SPISOR_OK && !is_kept_already) {
        status = runtime_set_secret(places, NEW_ID, new_name, old_value, &location, &refusal);
        status = status == SPISOR_OK ? runtime_get_secret(places, NEW_ID, new_name, &new_value, &refusal) : status;
        say(told, "key", new_name, status == SPISOR_OK && strcmp(old_value, new_value) == 0);
    } else if (!is_kept_already) {
        say(told, "key", name, 0);
    }
    int is_taken = status == SPISOR_OK && new_value != NULL && (is_kept_already || strcmp(old_value, new_value) == 0);
    if (!is_taken && refusal.detail != NULL) {
        fprintf(told, "  %s\n", refusal.detail);
    }
    provider_key_release(old_value);
    provider_key_release(new_value);
    spisor_refusal_release(&refusal);
    spisor_memory_release(new_name);
    return is_taken;
}

static int take_stored_secrets(const runtime_secret_places *places, FILE *told) {
    runtime_secret_names names = {NULL, 0};
    runtime_secret_answer answer =
        places->force_file_store ? RUNTIME_SECRET_UNAVAILABLE : runtime_secret_store_list(OLD_SECRETS, &names);
    int is_taken = answer == RUNTIME_SECRET_DONE || answer == RUNTIME_SECRET_UNAVAILABLE;
    if (!is_taken) {
        say(told, "keys", "in the system's credential store", 0);
    }
    for (size_t index = 0; index < names.count; index++) {
        is_taken = names.names[index] != NULL &&
                   take_secret(places, names.names[index] + strlen(OLD_SECRETS), told) && is_taken;
    }
    runtime_free_secret_names(&names);
    return is_taken;
}

static int take_filed_secrets(const runtime_secret_places *places, FILE *told) {
    runtime_secret_file_answer answer;
    cJSON *entries = runtime_read_secret_file(places->secrets_file, &answer);
    int is_taken = entries != NULL || say(told, "keys", places->secrets_file, 0);
    const cJSON *entry = NULL;
    cJSON_ArrayForEach(entry, entries) {
        if (strncmp(entry->string, OLD_SECRETS, strlen(OLD_SECRETS)) == 0) {
            is_taken = take_secret(places, entry->string + strlen(OLD_SECRETS), told) && is_taken;
        }
    }
    cJSON_Delete(entries);
    return is_taken;
}

int takeover_run(const char *portable, const runtime_secret_places *secrets, const char *const *homes, size_t home_count,
                 FILE *told) {
    int is_taken = take_folder(portable, told);
    is_taken = take_stored_secrets(secrets, told) && is_taken;
    is_taken = take_filed_secrets(secrets, told) && is_taken;
    is_taken = take_switch(portable, told) && is_taken;
    is_taken = take_models_in(portable, "/plugins/", "/config.json", told) && is_taken;
    for (size_t index = 0; index < home_count; index++) {
        char *config = text_joined(homes[index], "/config", NULL);
        is_taken = config != NULL && take_switch(config, told) && is_taken;
        is_taken = config != NULL && take_models_in(config, "/", ".json", told) && is_taken;
        spisor_memory_release(config);
    }
    return is_taken;
}
