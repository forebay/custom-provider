#ifndef CUSTOM_PROVIDER_PROVIDER_H
#define CUSTOM_PROVIDER_PROVIDER_H

#include "endpoint_accounts.h"
#include "forebay/connector.h"
#include "provider_settings.h"
#include "refused_thinking.h"
#include "said_once.h"
#include "token_table.h"
#include "weivel/services.h"
#include "wire_format.h"

typedef enum provider_log_level {
    PROVIDER_LOG_INFO = 1,
    PROVIDER_LOG_WARNING = 2
} provider_log_level;

/** What the provider reaches outside itself for; the accounts' folder and every pointer outlive it. */
typedef struct provider_hooks {
    const runtime_http *http;
    wire_services formats;
    endpoint_accounts accounts;
    const weivel_standard_secrets *secrets;
    setting_source settings;
    /** The text of services.json, NULL for none; the provider reads it into `settings.services`, and goes on without
     * a broken one. */
    const char *services;
    double (*now)(void);
    void (*log)(void *data, provider_log_level level, const char *line);
    /** NULL once the provider was ended: the host frees its log with the plugin's scope, and the provider stays. */
    void *log_data;
} provider_hooks;

/**
 * This plugin's `forebay.connector` implementation: `definition` first, so the very pointer provided is the
 * provider's, and its context the provider itself.
 */
typedef struct custom_provider {
    forebay_connector_definition definition;
    provider_hooks hooks;
    token_table *calls;
    /** The models an application was logged to have asked for more than they write. */
    said_once *lowered;
    /** The lines said once, whole. */
    said_once *notes;
    /** What was wrong with the settings when they were last read, as it was logged. */
    said_once *warned;
    refused_thinking *refused;
    service_list *services;
} custom_provider;

/** The refusal and the message of every call once the provider was ended. */
#define PROVIDER_STOPPED_MESSAGE "custom-provider was stopped"

/** A provider over `hooks`; NULL out of memory. */
custom_provider *custom_provider_open(const provider_hooks *hooks);

/** Counts a call that uses the provider's hooks, left with custom_provider_leave; 0 once the provider was ended. */
int custom_provider_enter(const custom_provider *provider);
void custom_provider_leave(const custom_provider *provider);

/** Waits for a lock until the provider is ended, for a call that no token cancels. */
lock_waiter custom_provider_waiter(const custom_provider *provider);

/**
 * Ends the provider: running calls and held streams are cancelled, later calls answer that it was stopped, and it
 * returns once every running call has, after which only the http, the wire formats and the provider itself are used.
 * Those stay whole until the last holder of an answer or a stream released it through the definition.
 */
void custom_provider_end(custom_provider *provider);

/** Frees the provider once no call runs in it and nothing it answered is held. NULL does nothing. */
void custom_provider_close(custom_provider *provider);

#endif
