#ifndef CUSTOM_PROVIDER_ACCOUNT_WORDS_H
#define CUSTOM_PROVIDER_ACCOUNT_WORDS_H

/** @file What a list says of an account's limits, alike for an endpoint with one account and with several. */

#include "endpoint_accounts.h"
#include "endpoint_list.h"

/** When the account can answer some model of the endpoint again, 0 for one no limit keeps from all of them. */
double account_limited_until(const endpoint_account *account, const endpoint *item);

/** `3 min`, `2 h 5 min`, rounded up; freed by the caller, NULL out of memory. */
char *account_wait_told(double milliseconds);

/** `limited for small for 3 min`, `limited for 3 models, the first for 3 min`, empty for none; freed by the caller. */
char *account_model_limits_told(const endpoint_account *account, double now);

/** `small` or `3 models` for those the vendor refused the account, empty for none; freed by the caller. */
char *account_refused_models_told(const endpoint_account *account);

#endif
