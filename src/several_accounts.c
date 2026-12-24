#include "several_accounts.h"

#include "account_words.h"
#include "provider_rules.h"
#include "spisor/allocation.h"
#include "text.h"

#define NO_CREDIT_STATUS 402
#define HOW_THEY_ARE_ASKED "The first free one answers, so a limited one is asked again as soon as its limit ends."

/** Whether a request may well be answered on the account, one that was refused last not counting. */
static int can_answer(const keyed_accounts *accounts, const provider *item, size_t index) {
    const provider_account *account = &accounts->list.items[index];
    return accounts->has_key[index] && account->refused_status == 0 && account->resting_until == 0 &&
           account_limited_until(account, item) == 0;
}

/** The first that can answer, the count when none can. */
static size_t next_to_answer(const keyed_accounts *accounts, const provider *item) {
    size_t index = 0;
    while (index < accounts->list.count && !can_answer(accounts, item, index)) {
        index++;
    }
    return index;
}

/** `told` with what `before` and `after` stand around, empty for an empty one; freed by the caller, as `told` is here. */
static char *framed(const char *before, char *told, const char *after) {
    char *sentence = told == NULL ? NULL : told[0] == '\0' ? spisor_memory_duplicate_text("") : text_joined(before, told, after, NULL);
    spisor_memory_release(told);
    return sentence;
}

/** How an account stands that some model can be asked on, and for which it cannot. */
static char *usable_standing(const provider_account *account, int is_next, double now) {
    char *limits = framed(" It is ", account_model_limits_told(account, now), ".");
    char *refused = framed(" The vendor refused its request for ", account_refused_models_told(account),
                           ", so the others are asked for that first.");
    char *standing = limits == NULL || refused == NULL
                         ? NULL
                         : text_joined(is_next ? " answers next." : " is ready.", limits, refused, " ", NULL);
    spisor_memory_release(refused);
    spisor_memory_release(limits);
    return standing;
}

static char *refused_standing(const provider_account *account) {
    char status[] = {(char)('0' + account->refused_status / 100 % 10), (char)('0' + account->refused_status / 10 % 10),
                     (char)('0' + account->refused_status % 10), '\0'};
    return account->refused_status == NO_CREDIT_STATUS
               ? spisor_memory_duplicate_text(" has no credit left. ")
               : text_joined(" had its key refused with ", status, ". ", NULL);
}

static char *standing_of(const keyed_accounts *accounts, const provider *item, size_t index, double now) {
    const provider_account *account = &accounts->list.items[index];
    if (!accounts->has_key[index]) {
        return spisor_memory_duplicate_text(" has no key for this address. ");
    }
    if (account->refused_status != 0) {
        return refused_standing(account);
    }
    double until = account_limited_until(account, item);
    return until != 0 ? framed(" is limited for ", account_wait_told(until - now), ". ")
                      : usable_standing(account, index == next_to_answer(accounts, item), now);
}

/** `account 2` as `Account 2`; NULL stays NULL. */
static char *starting_a_sentence(char *told) {
    if (told != NULL) {
        told[0] = 'A';
    }
    return told;
}

/** `said` with `more` behind it, both freed; NULL out of memory. */
static char *joined(char *said, char *more) {
    char *longer = said == NULL || more == NULL ? NULL : text_joined(said, more, NULL);
    spisor_memory_release(said);
    spisor_memory_release(more);
    return longer;
}

/** Who was asked last, as which one that was is told by nothing else; empty while none was. */
static char *last_asked(const keyed_accounts *accounts) {
    const provider_account *last = NULL;
    for (size_t index = 0; index < accounts->list.count; index++) {
        const provider_account *account = &accounts->list.items[index];
        if (account->asked_at > 0 && (last == NULL || account->asked_at >= last->asked_at)) {
            last = account;
        }
    }
    return last == NULL ? spisor_memory_duplicate_text("") : framed("", starting_a_sentence(account_told(last)), " was asked last. ");
}

/** What is said of them all, freed by the caller; NULL out of memory. */
static char *said_of(const keyed_accounts *accounts, const provider *item, const char *warning, double now) {
    char *said = spisor_memory_duplicate_text("");
    for (size_t index = 0; said != NULL && index < accounts->list.count; index++) {
        said = joined(said, starting_a_sentence(account_told(&accounts->list.items[index])));
        said = joined(said, standing_of(accounts, item, index, now));
    }
    said = joined(said, last_asked(accounts));
    said = joined(said, spisor_memory_duplicate_text(HOW_THEY_ARE_ASKED));
    return warning == NULL ? said : joined(said, text_joined(" ", warning, NULL));
}

/** When the first limit ends, 0 when none is limited. */
static double first_end(const keyed_accounts *accounts, const provider *item) {
    double first = 0;
    for (size_t index = 0; index < accounts->list.count; index++) {
        double until = accounts->has_key[index] ? account_limited_until(&accounts->list.items[index], item) : 0;
        first = until != 0 && (first == 0 || until < first) ? until : first;
    }
    return first;
}

spisor_status several_accounts_say(const keyed_accounts *accounts, const provider *item, double now, cJSON *shown) {
    int is_ready = next_to_answer(accounts, item) < accounts->list.count;
    double until = is_ready ? 0 : first_end(accounts, item);
    const char *state = is_ready ? "ready" : until != 0 ? "limited" : "problem";
    char *said = said_of(accounts, item, provider_warning(item), now);
    int is_said = said != NULL && cJSON_AddStringToObject(shown, "state", state) != NULL &&
                  cJSON_AddStringToObject(shown, "said", said) != NULL &&
                  (until == 0 || cJSON_AddNumberToObject(shown, "until", until) != NULL) &&
                  (is_ready || until != 0 ||
                   cJSON_AddStringToObject(shown, "fix", "set a new key, top an account up at the vendor, or add another") !=
                       NULL);
    spisor_memory_release(said);
    return is_said ? SPISOR_OK : SPISOR_OUT_OF_MEMORY;
}
