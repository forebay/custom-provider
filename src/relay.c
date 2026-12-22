#include "relay.h"

#include "spisor/definition.h"

spisor_status relay_refusal(spisor_status status, spisor_refusal *given, refusal_release release, void *context,
                            spisor_refusal *refusal) {
    if (status == SPISOR_REFUSED || status == SPISOR_MALFORMED) {
        status = spisor_refuse_as(refusal, status, given->detail, given->fix);
    }
    release(context, given);
    return status;
}
