#ifndef CUSTOM_CONNECTOR_TEST_SCRATCH_H
#define CUSTOM_CONNECTOR_TEST_SCRATCH_H

#include <stdio.h>
#include <time.h>

#include "spisor/file.h"

#if defined(_WIN32)
#include <process.h>
#define scratch_process_id() _getpid()
#else
#include <unistd.h>
#define scratch_process_id() getpid()
#endif

/** A fresh folder per call, under one unique to this run, so a re-run never sees old state. */
static inline void scratch_folder(char *folder, size_t capacity) {
    static int made = 0;
    snprintf(folder, capacity, "%s/run-%ld-%d/case-%d", CUSTOM_CONNECTOR_SCRATCH_PATH, (long)time(NULL),
             (int)scratch_process_id(), ++made);
    spisor_make_directories(folder);
}

#endif
