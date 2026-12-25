#ifndef CUSTOM_CONNECTOR_PATIENT_LOCK_H
#define CUSTOM_CONNECTOR_PATIENT_LOCK_H

#include "spisor/status.h"

/** Who waits for a lock: `is_over`, asked over `data` while another holds it, says whether the wait is of no use now. */
typedef struct lock_waiter {
    int (*is_over)(const void *data);
    const void *data;
} lock_waiter;

/** An exclusive lock on a file, which the system drops with the process that holds it. */
typedef struct patient_lock patient_lock;

/**
 * Takes the lock on the file at `path`, making the file, and waits while another thread or process holds it. A free
 * lock is taken whatever the waiter says. Released with patient_lock_release, and never taken twice, since it would
 * wait for itself.
 *
 * @return OK; NONE when the waiter was over; REFUSED when the file cannot be opened or locked; OUT_OF_MEMORY.
 *
 * @implNote spisor/lock.h waits in the system, where nothing but the holder ends it, so this one asks and pauses.
 */
spisor_status patient_lock_take(const char *path, const lock_waiter *waiter, patient_lock **lock);

/** Drops the lock and frees it. NULL does nothing. */
void patient_lock_release(patient_lock *lock);

#endif
