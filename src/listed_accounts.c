#include "listed_accounts.h"

#include "endpoint_pause.h"
#include "endpoint_rules.h"
#include "keyed_accounts.h"
#include "spisor/allocation.h"

/** The accounts answered and the list their ids are in. */
typedef struct listed_accounts {
    keyed_accounts keyed;
    forebay_provider_account *accounts;
} listed_accounts;

static void free_listed(listed_accounts *listed) {
    if (listed != NULL) {
        keyed_accounts_free(&listed->keyed);
        spisor_memory_release(listed->accounts);
        spisor_memory_release(listed);
    }
}

static forebay_provider_account told(const endpoint_account *account) {
    forebay_provider_account listed = {0};
    listed.id = account->id;
    listed.available = account->resting_until == 0 ? 1u : 0u;
    listed.knows_available_at = account->is_limited ? 1u : 0u;
    listed.available_at = account->is_limited ? account->resting_until : 0;
    return listed;
}

/** Answers those of the listed accounts that have a key. */
static void answer_with(listed_accounts *listed, forebay_connector_accounts_answer *answer) {
    for (size_t index = 0; index < listed->keyed.list.count; index++) {
        if (listed->keyed.has_key[index]) {
            listed->accounts[answer->count++] = told(&listed->keyed.list.items[index]);
        }
    }
    answer->accounts = answer->count == 0 ? NULL : listed->accounts;
    answer->storage = listed;
}

static spisor_status list_unpaused(const provider_hooks *hooks, const endpoint_resolution *served,
                                   forebay_connector_accounts_answer *answer, spisor_refusal *refusal) {
    listed_accounts *listed = spisor_memory_allocate_zeroed(1, sizeof *listed);
    spisor_status status =
        listed == NULL ? SPISOR_OUT_OF_MEMORY : keyed_accounts_for_model(hooks, served->endpoint, served->model, &listed->keyed, refusal);
    if (status == SPISOR_OK) {
        listed->accounts = spisor_memory_allocate_zeroed(listed->keyed.list.count, sizeof *listed->accounts);
        status = listed->accounts == NULL ? SPISOR_OUT_OF_MEMORY : SPISOR_OK;
    }
    if (status != SPISOR_OK) {
        free_listed(listed);
        return status;
    }
    answer_with(listed, answer);
    return status;
}

static spisor_status list_endpoint(const provider_hooks *hooks, const endpoint_resolution *served,
                                   forebay_connector_accounts_answer *answer, spisor_refusal *refusal) {
    int paused = 0;
    spisor_status status = endpoint_pause_read(&hooks->accounts, served->endpoint->id, &paused, refusal);
    return status == SPISOR_OK && !paused ? list_unpaused(hooks, served, answer, refusal) : status;
}

static spisor_status list_model(const provider_hooks *hooks, const endpoint_list *endpoints, const char *model,
                                forebay_connector_accounts_answer *answer, spisor_refusal *refusal) {
    endpoint_resolution resolution;
    if (!endpoint_resolve(endpoints, model, &resolution)) {
        return SPISOR_OUT_OF_MEMORY;
    }
    spisor_status status =
        resolution.endpoint == NULL ? SPISOR_OK : list_endpoint(hooks, &resolution, answer, refusal);
    spisor_memory_release(resolution.problem);
    return status;
}

spisor_status listed_accounts_fill(const provider_hooks *hooks, const char *model, forebay_connector_accounts_answer *answer,
                                   spisor_refusal *refusal) {
    provider_settings settings;
    spisor_status status = provider_settings_read(&hooks->settings, hooks->http, &settings, refusal);
    if (status == SPISOR_OK) {
        status = list_model(hooks, &settings.endpoints, model, answer, refusal);
    }
    provider_settings_release(&settings);
    return status;
}

void listed_accounts_release(forebay_connector_accounts_answer *answer) {
    free_listed(answer->storage);
    answer->accounts = NULL;
    answer->count = 0;
    answer->storage = NULL;
}
