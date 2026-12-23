#include "plugin.h"
#include "spisor/json_allocation.h"

/**
 * @file
 * What the shared library does as it loads and unloads. Loading installs cJSON's hooks once, before any thread of the
 * host can reach its cJSON, since cJSON_InitHooks first resets them to malloc and free: installing them later could let
 * one allocation and its free use different allocators. A test that links the library's objects statically installs
 * them on the first line of its main instead. Unloading frees the ended activations.
 */

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

/** `process_ends` is NULL when the library alone is unloaded; memory needs no freeing when the process ends. */
BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID process_ends) {
    (void)instance;
    if (reason == DLL_PROCESS_ATTACH) {
        spisor_json_use_library_allocator();
    } else if (reason == DLL_PROCESS_DETACH && process_ends == NULL) {
        plugin_release_ended_activations();
    }
    return TRUE;
}

#else

__attribute__((constructor, used)) static void install_json_allocator(void) {
    spisor_json_use_library_allocator();
}

__attribute__((destructor, used)) static void release_ended_activations(void) {
    plugin_release_ended_activations();
}

#endif
