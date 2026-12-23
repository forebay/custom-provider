#if !defined(_WIN32)
#define _DEFAULT_SOURCE
#endif

#include "patient_lock.h"

#include "pause.h"
#include "spisor/allocation.h"

#if defined(_WIN32)

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <wchar.h>

#define EXTENDED_PREFIX L"\\\\?\\"
#define EXTENDED_PREFIX_LENGTH 4

typedef HANDLE lock_file;

/** The UTF-8 path as UTF-16, freed by the caller; NULL out of memory or for a path that is not UTF-8. */
static wchar_t *wide_of(const char *path) {
    int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, NULL, 0);
    wchar_t *wide = length <= 0 ? NULL : spisor_memory_allocate((size_t)length * sizeof *wide);
    if (wide != NULL) {
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, wide, length);
    }
    return wide;
}

/** The path in full after the prefix that lifts the system's limit on its length, freed by the caller; NULL for none. */
static wchar_t *extended_path_of(const wchar_t *wide) {
    DWORD needed = GetFullPathNameW(wide, 0, NULL, NULL);
    wchar_t *path = needed == 0 ? NULL : spisor_memory_allocate((EXTENDED_PREFIX_LENGTH + needed) * sizeof *path);
    if (path == NULL) {
        return NULL;
    }
    wchar_t *full = path + EXTENDED_PREFIX_LENGTH;
    if (GetFullPathNameW(wide, needed, full, NULL) >= needed) {
        spisor_memory_release(path);
        return NULL;
    }
    if (wcsncmp(full, L"\\\\", 2) == 0) {
        wmemmove(path, full, wcslen(full) + 1);
    } else {
        wmemcpy(path, EXTENDED_PREFIX, EXTENDED_PREFIX_LENGTH);
    }
    return path;
}

static spisor_status open_file(const char *path, lock_file *file) {
    wchar_t *wide = wide_of(path);
    wchar_t *extended = wide == NULL ? NULL : extended_path_of(wide);
    spisor_memory_release(wide);
    if (extended == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    *file = CreateFileW(extended, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                        NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    spisor_memory_release(extended);
    return *file == INVALID_HANDLE_VALUE ? SPISOR_REFUSED : SPISOR_OK;
}

static void close_file(lock_file file) {
    CloseHandle(file);
}

/** OK; NONE while another holds it; REFUSED when it cannot be locked. */
static spisor_status try_lock(lock_file file) {
    OVERLAPPED whole = {0};
    if (LockFileEx(file, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &whole)) {
        return SPISOR_OK;
    }
    return GetLastError() == ERROR_LOCK_VIOLATION ? SPISOR_NONE : SPISOR_REFUSED;
}

static void unlock(lock_file file) {
    OVERLAPPED whole = {0};
    UnlockFileEx(file, 0, 1, 0, &whole);
}

#else

#include <errno.h>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

typedef int lock_file;

static spisor_status open_file(const char *path, lock_file *file) {
    *file = open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    return *file < 0 ? SPISOR_REFUSED : SPISOR_OK;
}

static void close_file(lock_file file) {
    close(file);
}

/** OK; NONE while another holds it; REFUSED when it cannot be locked. */
static spisor_status try_lock(lock_file file) {
    if (flock(file, LOCK_EX | LOCK_NB) == 0) {
        return SPISOR_OK;
    }
    return errno == EWOULDBLOCK || errno == EINTR ? SPISOR_NONE : SPISOR_REFUSED;
}

static void unlock(lock_file file) {
    flock(file, LOCK_UN);
}

#endif

struct patient_lock {
    lock_file file;
};

static spisor_status wait_for(lock_file file, const lock_waiter *waiter) {
    spisor_status status = try_lock(file);
    while (status == SPISOR_NONE && !waiter->is_over(waiter->data)) {
        pause_briefly();
        status = try_lock(file);
    }
    return status;
}

spisor_status patient_lock_take(const char *path, const lock_waiter *waiter, patient_lock **lock) {
    patient_lock *taken = spisor_memory_allocate(sizeof *taken);
    *lock = NULL;
    if (taken == NULL) {
        return SPISOR_OUT_OF_MEMORY;
    }
    spisor_status status = open_file(path, &taken->file);
    if (status == SPISOR_OK) {
        status = wait_for(taken->file, waiter);
        if (status == SPISOR_OK) {
            *lock = taken;
            return SPISOR_OK;
        }
        close_file(taken->file);
    }
    spisor_memory_release(taken);
    return status;
}

void patient_lock_release(patient_lock *lock) {
    if (lock != NULL) {
        unlock(lock->file);
        close_file(lock->file);
        spisor_memory_release(lock);
    }
}
