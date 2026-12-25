#ifndef CUSTOM_CONNECTOR_CONNECTOR_H
#define CUSTOM_CONNECTOR_CONNECTOR_H

#include "provider_accounts.h"
#include "forebay/connector.h"
#include "connector_settings.h"
#include "refused_thinking.h"
#include "said_once.h"
#include "token_table.h"
#include "weivel/services.h"
#include "wire_format.h"

typedef enum connector_log_level {
    CONNECTOR_LOG_INFO = 1,
    CONNECTOR_LOG_WARNING = 2
} connector_log_level;

/** What the connector reaches outside itself for; the accounts' folder and every pointer outlive it. */
typedef struct connector_hooks {
    const runtime_http *http;
    wire_services formats;
    provider_accounts accounts;
    const weivel_standard_secrets *secrets;
    setting_source settings;
    /** The text of services.json, NULL for none; the connector reads it into `settings.services`, and goes on without
     * a broken one. */
    const char *services;
    double (*now)(void);
    void (*log)(void *data, connector_log_level level, const char *line);
    /** NULL once the connector was ended: the host frees its log with the plugin's scope, and the connector stays. */
    void *log_data;
} connector_hooks;

/**
 * This plugin's `forebay.connector` implementation: `definition` first, so the very pointer provided is the
 * connector's, and its context the connector itself.
 */
typedef struct custom_connector {
    forebay_connector_definition definition;
    connector_hooks hooks;
    token_table *calls;
    /** The models an application was logged to have asked for more than they write. */
    said_once *lowered;
    /** The lines said once, whole. */
    said_once *notes;
    /** What was wrong with the settings when they were last read, as it was logged. */
    said_once *warned;
    refused_thinking *refused;
    service_list *services;
} custom_connector;

/** The refusal and the message of every call once the connector was ended. */
#define CONNECTOR_STOPPED_MESSAGE "custom-connector was stopped"

/** A connector over `hooks`; NULL out of memory. */
custom_connector *custom_connector_open(const connector_hooks *hooks);

/** Counts a call that uses the connector's hooks, left with custom_connector_leave; 0 once the connector was ended. */
int custom_connector_enter(const custom_connector *connector);
void custom_connector_leave(const custom_connector *connector);

/** Waits for a lock until the connector is ended, for a call that no token cancels. */
lock_waiter custom_connector_waiter(const custom_connector *connector);

/**
 * Ends the connector: running calls and held streams are cancelled, later calls answer that it was stopped, and it
 * returns once every running call has, after which only the http, the wire formats and the connector itself are used.
 * Those stay whole until the last holder of an answer or a stream released it through the definition.
 */
void custom_connector_end(custom_connector *connector);

/** Frees the connector once no call runs in it and nothing it answered is held. NULL does nothing. */
void custom_connector_close(custom_connector *connector);

#endif
