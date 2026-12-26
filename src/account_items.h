#ifndef CUSTOM_CONNECTOR_ACCOUNT_ITEMS_H
#define CUSTOM_CONNECTOR_ACCOUNT_ITEMS_H

/** @file What a listed item says of an account and of its key, alike for a provider with one account and for each of several. */

#include "cJSON.h"
#include "keyed_accounts.h"

/** How an item stands; `said` and `fix` NULL for nothing. */
typedef struct item_words {
    const char *state;
    const char *said;
    const char *fix;
} item_words;

extern const item_words ITEM_PAUSED;

/** The provider whose accounts are listed, the time, and whether the user paused it. */
typedef struct account_view {
    const provider *item;
    double now;
    int is_paused;
} account_view;

/** 0 out of memory. */
int item_add_text(cJSON *shown, const char *name, const char *text);

spisor_status item_say(cJSON *shown, item_words words);

/** Says how the account stands, `warning` behind a key that is saved, NULL for none; OK or OUT_OF_MEMORY. */
spisor_status account_item_say(const account_view *view, const provider_account *account, account_key has_key,
                               const char *warning, cJSON *shown);

/** Adds `credential`, whether there is a key, never the key; 0 out of memory. */
int item_add_credential(cJSON *shown, account_key has_key);

/** Adds the provider's `credential` and, where it has several accounts, `accounts` with each; OK or OUT_OF_MEMORY. */
spisor_status account_items_add(const account_view *view, const keyed_accounts *accounts, cJSON *shown);

#endif
