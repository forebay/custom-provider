#ifndef CUSTOM_CONNECTOR_SERVICE_LIST_H
#define CUSTOM_CONNECTOR_SERVICE_LIST_H

/** @file The entries of services.json as the connector reads them; services.schema.json says what each may hold. */

#include "effort.h"
#include "provider_sizes.h"
#include "spisor/status.h"
#include "spisor/value.h"

typedef struct service_list service_list;

/** What is known of one model: 0 and not stated for what is not. */
typedef struct service_model {
    provider_sizes sizes;
    effort_list efforts;
} service_model;

/** Reads the text of services.json into `*list`, freed with service_list_free. OK; MALFORMED for any other text; OUT_OF_MEMORY. */
spisor_status service_list_open(const char *text, service_list **list);

/** NULL does nothing. */
void service_list_free(service_list *list);

/** How many entries there are, 0 for a list of NULL. */
size_t service_count(const service_list *list);
const spisor_value *service_at(const service_list *list, size_t index);

/** The entry called `id`, NULL for none, for an `id` of NULL and for a list of NULL. */
const spisor_value *service_named(const service_list *list, const char *id);

/** What the entry says of the model; 0 when it does not list it, or `service` is NULL. */
int service_model_named(const spisor_value *service, const char *model, service_model *known);

/** Why one person may not simply use several accounts there, in the entry's own words; NULL when nothing speaks against it. */
const char *service_accounts_warning(const spisor_value *service);

/** The address the entry has for it now, NULL for none. */
const char *service_address(const spisor_value *service);

/** Whether its list of models is answered to a right key alone, so that asking for it checked the key. */
int service_checks_keys(const spisor_value *service);

/** What to do when it does not answer, NULL when the entry has no advice. */
const char *service_silent_advice(const spisor_value *service);

/** Whether the service has no use for a key. */
int service_takes_no_key(const spisor_value *service);

#endif
