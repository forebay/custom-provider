#include "clock.h"

#include <time.h>

#define MILLISECONDS_PER_SECOND 1000
#define NANOSECONDS_PER_MILLISECOND 1000000L

double clock_now(void) {
    struct timespec now;
    if (timespec_get(&now, TIME_UTC) != TIME_UTC) {
        return (double)time(NULL) * MILLISECONDS_PER_SECOND;
    }
    return (double)now.tv_sec * MILLISECONDS_PER_SECOND + (double)(now.tv_nsec / NANOSECONDS_PER_MILLISECOND);
}
