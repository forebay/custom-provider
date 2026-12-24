/**
 * @file
 * The plugin's entry on weivel/c's layer. Activation finds the host's http, secrets, config and folder and
 * forebay-library's accounts and wire formats, provides `forebay.provider`, and registers the methods
 * `custom-provider:keys`; deactivation ends the provider and waits for the calls inside it.
 */

#include <string.h>

#include <weivel/c/context.h>
#include <weivel/c/host/entry.h>

#include "clock.h"
#include "plugin.h"
#include "plugin_config.h"
#include "plugin_keys.h"
#include "services_text.h"
#include "provider.h"
#include "spisor/allocation.h"
#include "spisor/mutex.h"
#include "spisor/path.h"
#include "text.h"

#if defined(_WIN32)
#define CUSTOM_PROVIDER_EXPORT __declspec(dllexport)
#define ON_WINDOWS 1
#else
#define CUSTOM_PROVIDER_EXPORT __attribute__((visibility("default")))
#define ON_WINDOWS 0
#endif

#define PROVIDER_CAPABILITY "forebay.provider"
#define ACCOUNTS_SERVICE "accounts"
#define KEYS_SERVICE "custom-provider:keys"
#define ACCOUNTS_FOLDER "accounts"
#define LONGEST_LINE 2000

/**
 * One activation: its context, NULL once it ended, the folder it keeps the endpoints' accounts in, the provider and the
 * actions.
 */
typedef struct activation {
    weivel_c_context *context;
    char *accounts_folder;
    custom_provider *provider;
    plugin_keys keys;
    struct activation *earlier;
} activation;

/**
 * Every activation this process made, under `activations_lock`, since scopes start on any thread.
 *
 * @implNote An ended one stays, its provider too: a host releases answers and streams through the provider's own
 * definition after the plugin was deactivated, and nothing tells when the last of them is gone. What stays, until the
 * library is unloaded, is a few hundred bytes for each time the plugin was activated.
 */
static activation *newest_activation;
static spisor_mutex activations_lock = SPISOR_MUTEX_INIT;

/** Takes the context's activation out of use, so no second deactivation finds it; NULL when it has none. */
static activation *take_activation(const weivel_c_context *context) {
    spisor_mutex_lock(&activations_lock);
    activation *found = newest_activation;
    while (found != NULL && found->context != context) {
        found = found->earlier;
    }
    if (found != NULL) {
        found->context = NULL;
    }
    spisor_mutex_unlock(&activations_lock);
    return found;
}

static void keep_activation(activation *self) {
    spisor_mutex_lock(&activations_lock);
    self->earlier = newest_activation;
    newest_activation = self;
    spisor_mutex_unlock(&activations_lock);
}

static const void *service(void *context, const char *id) {
    void *found = NULL;
    return weivel_c_context_get_service(context, id, &found, NULL) == WEIVEL_C_STATUS_OK ? found : NULL;
}

/** @implNote The context's own log ends in the host's standard error, which no file keeps and nobody is shown. */
static void log_line(void *data, provider_log_level level, const char *line) {
    const weivel_standard_log *log = data;
    uint32_t standard_level = level == PROVIDER_LOG_WARNING ? WEIVEL_STANDARD_LOG_WARN : WEIVEL_STANDARD_LOG_INFO;
    char *plain = log == NULL ? NULL : text_plain(line, LONGEST_LINE);
    if (plain != NULL) {
        log->write(log->context, standard_level, plain, NULL, NULL);
    }
    spisor_memory_release(plain);
}

static int find_accounts_folder(activation *self, const char **why) {
    const weivel_standard_paths *paths = service(self->context, WEIVEL_STANDARD_SERVICE_PATHS);
    const char *folder = NULL;
    if (paths == NULL || paths->plugin(paths->context, &folder) != WEIVEL_STATUS_OK || folder == NULL) {
        *why = "the host names no folder for the plugin";
        return 0;
    }
    const char *segments[] = {folder, ACCOUNTS_FOLDER};
    self->accounts_folder = spisor_path_join(ON_WINDOWS, segments, 2);
    *why = "out of memory";
    return self->accounts_folder != NULL;
}

/** The services every request needs; 0 with `*why` naming one the host does not offer. */
static int find_services(const activation *self, provider_hooks *hooks, const char **why) {
    const weivel_standard_config *config = service(self->context, WEIVEL_STANDARD_SERVICE_CONFIG);
    hooks->http = service(self->context, RUNTIME_HTTP_SERVICE);
    hooks->secrets = service(self->context, WEIVEL_STANDARD_SERVICE_SECRETS);
    hooks->accounts.service = service(self->context, ACCOUNTS_SERVICE);
    hooks->settings.data = (void *)config;
    hooks->settings.read = plugin_config_read;
    hooks->log_data = (void *)service(self->context, WEIVEL_STANDARD_SERVICE_LOG);
    hooks->log = log_line;
    if (config == NULL || !plugin_config_readable(config)) {
        *why = "the host offers the plugin no config that can read a setting whole";
    } else if (hooks->http == NULL) {
        *why = "the host offers the plugin no http";
    } else if (!WEIVEL_STANDARD_OFFERS(runtime_http, hooks->http, clear_note)) {
        *why = "the host offers the plugin no http that tells what travels in clear";
    } else if (hooks->secrets == NULL) {
        *why = "the host offers the plugin no secrets";
    } else if (hooks->log_data == NULL) {
        *why = "the host offers the plugin no log";
    } else if (hooks->accounts.service == NULL ||
               wire_services_find(&hooks->formats, service, self->context) != NULL) {
        *why = "the host offers the plugin no accounts or lacks a wire format: forebay-library must be installed";
    } else {
        return 1;
    }
    return 0;
}

static int open_provider(activation *self, const char **why) {
    provider_hooks hooks;
    memset(&hooks, 0, sizeof hooks);
    if (!find_services(self, &hooks, why)) {
        return 0;
    }
    hooks.accounts.folder = self->accounts_folder;
    hooks.services = SERVICES_TEXT;
    hooks.now = clock_now;
    self->provider = custom_provider_open(&hooks);
    *why = "out of memory";
    return self->provider != NULL;
}

static int offer(activation *self, const char **why) {
    if (weivel_c_context_provide_capability(self->context, PROVIDER_CAPABILITY, &self->provider->definition, NULL,
                                            NULL) != WEIVEL_C_STATUS_OK) {
        *why = "forebay.provider could not be provided";
        return 0;
    }
    plugin_keys_describe(&self->keys, self->provider);
    if (weivel_c_context_register_methods(self->context, KEYS_SERVICE, &self->keys.methods, NULL, NULL, NULL) !=
        WEIVEL_C_STATUS_OK) {
        *why = "the key actions could not be registered";
        return 0;
    }
    return 1;
}

/** Ends the activation's provider, after which nothing reads the accounts folder. */
static void end_activation(activation *self) {
    if (self->provider != NULL) {
        custom_provider_end(self->provider);
    }
    spisor_memory_release(self->accounts_folder);
    self->accounts_folder = NULL;
}

/** @implNote Takes no lock: a thread the process ended in the middle of a call could still hold it. */
void plugin_release_ended_activations(void) {
    activation **link = &newest_activation;
    while (*link != NULL) {
        activation *self = *link;
        if (self->context != NULL) {
            link = &self->earlier;
            continue;
        }
        *link = self->earlier;
        custom_provider_close(self->provider);
        spisor_memory_release(self);
    }
}

static uint32_t activate(void *data, weivel_c_context *context, weivel_c_completion *completion, const char **reason) {
    (void)data;
    (void)completion;
    activation *self = spisor_memory_allocate_zeroed(1, sizeof *self);
    if (self == NULL) {
        *reason = "out of memory";
        return WEIVEL_C_ENTRY_FAILED;
    }
    self->context = context;
    keep_activation(self);
    if (!find_accounts_folder(self, reason) || !open_provider(self, reason) || !offer(self, reason)) {
        end_activation(take_activation(context));
        return WEIVEL_C_ENTRY_FAILED;
    }
    return WEIVEL_C_ENTRY_DONE;
}

static uint32_t deactivate(void *data, weivel_c_context *context, weivel_c_completion *completion,
                           const char **reason) {
    (void)data;
    (void)completion;
    (void)reason;
    activation *self = take_activation(context);
    if (self != NULL) {
        end_activation(self);
    }
    return WEIVEL_C_ENTRY_DONE;
}

CUSTOM_PROVIDER_EXPORT weivel_c_status weivel_c_plugin_entry(weivel_c_entry *entry) {
    entry->activate = activate;
    entry->deactivate = deactivate;
    entry->data = NULL;
    return WEIVEL_C_STATUS_OK;
}
