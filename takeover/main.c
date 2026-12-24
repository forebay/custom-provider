#include <string.h>

#include "takeover.h"

#define USAGE                                                                                                          \
    "usage: takeover [--file-store] <portable folder> <secrets file> [<home of a loader>...]\n"                        \
    "Copies what the plugin custom-provider kept to custom-connector. Close every window first. Nothing is deleted.\n"

int main(int count, char **arguments) {
    int skipped = count > 1 && strcmp(arguments[1], "--file-store") == 0 ? 1 : 0;
    if (count - skipped < 3) {
        fputs(USAGE, stderr);
        return 2;
    }
    const runtime_secret_places secrets = {(uint32_t)sizeof secrets, arguments[2 + skipped], (uint32_t)skipped};
    int is_taken = takeover_run(arguments[1 + skipped], &secrets, (const char *const *)arguments + 3 + skipped,
                                (size_t)(count - 3 - skipped), stdout);
    puts(is_taken ? "Everything is taken over. What stands under the earlier name was left there."
                  : "Not everything was taken over: see FAILED above. Nothing was deleted, so run it again once mended.");
    return is_taken ? 0 : 1;
}
