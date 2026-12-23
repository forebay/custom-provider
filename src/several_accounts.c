#include "several_accounts.h"

#include <math.h>
#include <stdio.h>

#include "spisor/allocation.h"
#include "text.h"

#define STANDING_BYTES 96
#define MILLISECONDS_PER_MINUTE 60000.0
#define MINUTES_PER_HOUR 60
#define NO_CREDIT_STATUS 402
#define HOW_THEY_ARE_ASKED "The first free one answers, so a limited one is asked again as soon as its limit ends."

/** Whether a request may well be answered on the account, one that was refused last not counting. */
static int can_answer(const keyed_accounts *accounts, size_t index) {
    const endpoint_account *account = &accounts->list.items[index];
    return accounts->has_key[index] && account->refused_status == 0 && account->resting_until == 0;
}

/** The first that can answer, the count when none can. */
static size_t next_to_answer(const keyed_accounts *accounts) {
    size_t index = 0;
    while (index < accounts->list.count && !can_answer(accounts, index)) {
        index++;
    }
    return index;
}

/** @implNote The wait and not the time of day, which the plugin does not know as the user's clock shows it. */
static void write_wait(char *standing, double milliseconds) {
    long minutes = (long)ceil(milliseconds / MILLISECONDS_PER_MINUTE);
    if (minutes < MINUTES_PER_HOUR) {
        snprintf(standing, STANDING_BYTES, " is limited for %ld min. ", minutes);
    } else {
        snprintf(standing, STANDING_BYTES, " is limited for %ld h %ld min. ", minutes / MINUTES_PER_HOUR,
                 minutes % MINUTES_PER_HOUR);
    }
}

static void write_standing(char *standing, const keyed_accounts *accounts, size_t index, double now) {
    const endpoint_account *account = &accounts->list.items[index];
    if (!accounts->has_key[index]) {
        snprintf(standing, STANDING_BYTES, " has no key for this address. ");
    } else if (account->refused_status == NO_CREDIT_STATUS) {
        snprintf(standing, STANDING_BYTES, " has no credit left. ");
    } else if (account->refused_status != 0) {
        snprintf(standing, STANDING_BYTES, " had its key refused with %u. ", (unsigned)account->refused_status);
    } else if (account->is_limited) {
        write_wait(standing, account->resting_until - now);
    } else {
        snprintf(standing, STANDING_BYTES, "%s", index == next_to_answer(accounts) ? " answers next. " : " is ready. ");
    }
}

/** `account 2` as `Account 2`; NULL stays NULL. */
static char *starting_a_sentence(char *told) {
    if (told != NULL) {
        told[0] = 'A';
    }
    return told;
}

/** What is said of them all, freed by the caller; NULL out of memory. */
static char *said_of(const keyed_accounts *accounts, const char *warning, double now) {
    char *said = spisor_memory_duplicate_text("");
    for (size_t index = 0; said != NULL && index < accounts->list.count; index++) {
        char standing[STANDING_BYTES];
        char *told = starting_a_sentence(account_told(&accounts->list.items[index]));
        write_standing(standing, accounts, index, now);
        char *longer = told == NULL ? NULL : text_joined(said, told, standing, NULL);
        spisor_memory_release(told);
        spisor_memory_release(said);
        said = longer;
    }
    char *whole = said == NULL ? NULL
                               : text_joined(said, HOW_THEY_ARE_ASKED, warning == NULL ? "" : " ",
                                             warning == NULL ? "" : warning, NULL);
    spisor_memory_release(said);
    return whole;
}

/** When the first limit ends, 0 when none is limited. */
static double first_end(const keyed_accounts *accounts) {
    double first = 0;
    for (size_t index = 0; index < accounts->list.count; index++) {
        const endpoint_account *account = &accounts->list.items[index];
        if (accounts->has_key[index] && account->is_limited && (first == 0 || account->resting_until < first)) {
            first = account->resting_until;
        }
    }
    return first;
}

spisor_status several_accounts_say(const keyed_accounts *accounts, const char *warning, double now, cJSON *shown) {
    int is_ready = next_to_answer(accounts) < accounts->list.count;
    double until = is_ready ? 0 : first_end(accounts);
    const char *state = is_ready ? "ready" : until != 0 ? "limited" : "problem";
    char *said = said_of(accounts, warning, now);
    int is_said = said != NULL && cJSON_AddStringToObject(shown, "state", state) != NULL &&
                  cJSON_AddStringToObject(shown, "said", said) != NULL &&
                  (until == 0 || cJSON_AddNumberToObject(shown, "until", until) != NULL) &&
                  (is_ready || until != 0 ||
                   cJSON_AddStringToObject(shown, "fix", "set a new key, top an account up at the vendor, or add another") !=
                       NULL);
    spisor_memory_release(said);
    return is_said ? SPISOR_OK : SPISOR_OUT_OF_MEMORY;
}
