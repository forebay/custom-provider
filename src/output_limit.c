#include "output_limit.h"

#include <string.h>

/** The least `budget_tokens` Anthropic takes, which must also be under `max_tokens`. */
#define LEAST_BUDGET 1024
/** What a request naming a budget and no maximum is taken to want past it, as forebay-library's anthropic gives it. */
#define ROOM_PAST_BUDGET 4096

static int has_budget(const forebay_ir_request *request) {
    return request->thinking != NULL && request->thinking->enabled && request->thinking->has_budget_tokens;
}

/** The maximum the request asks for, one naming only a budget taken to want room past it; 0 for one naming neither. */
static uint64_t asked_of(const forebay_ir_request *request) {
    if (request->has_max_tokens) {
        return request->max_tokens;
    }
    return has_budget(request) ? request->thinking->budget_tokens + ROOM_PAST_BUDGET : 0;
}

/** Lowers the budget as the maximum was from `asked`, no further than the least one while that has room. */
static void lower_budget(forebay_ir_request *request, uint64_t asked, const wire_format *format,
                         forebay_ir_thinking *thinking) {
    uint64_t budget = request->thinking->budget_tokens;
    uint64_t least = budget < LEAST_BUDGET ? budget : LEAST_BUDGET;
    uint64_t lowered = (uint64_t)((double)budget / (double)asked * (double)request->max_tokens);
    lowered = lowered < least && least < request->max_tokens ? least : lowered;
    memset(thinking, 0, sizeof *thinking);
    thinking->size = (uint32_t)sizeof *thinking;
    thinking->enabled = request->thinking->enabled;
    thinking->has_budget_tokens = request->thinking->has_budget_tokens;
    thinking->budget_tokens = lowered;
    request->thinking = lowered < LEAST_BUDGET && format == wire_format_named("anthropic") ? NULL : thinking;
}

int output_limit_ask(forebay_ir_request *request, uint64_t most, const wire_format *format,
                     forebay_ir_thinking *thinking) {
    int is_named = request->has_max_tokens != 0;
    uint64_t asked = asked_of(request);
    if (most == 0 || (is_named && asked <= most)) {
        return 0;
    }
    request->has_max_tokens = 1;
    request->max_tokens = most;
    if (has_budget(request) && asked > most) {
        lower_budget(request, asked, format, thinking);
    }
    return is_named;
}
