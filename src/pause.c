/** @implNote Apart from clock.c, since this definition hides timespec_get from it in macOS's headers. */
#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#endif

#include "pause.h"

#if defined(_WIN32)

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

void pause_briefly(void) {
    Sleep(1);
}

#else

#include <time.h>

void pause_briefly(void) {
    struct timespec millisecond = {0, 1000000L};
    nanosleep(&millisecond, NULL);
}

#endif
