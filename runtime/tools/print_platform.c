#include "agentlang_platform.h"

#include <stdio.h>
#include <stdlib.h>

int main(void) {
    al_json_t json = {0};
    const char *error = NULL;
    if (!al_platform_write_manifest(&json)) {
        error = "could not encode platform manifest";
    } else {
        size_t len = al_json_size(&json);
        if (fwrite(al_json_data(&json), 1, len, stdout) != len ||
            fputc('\n', stdout) == EOF || fflush(stdout) == EOF) {
            error = "could not write platform manifest";
        }
    }
    al_json_destroy(&json);
    if (!error) return EXIT_SUCCESS;
    fprintf(stderr, "print_platform: %s\n", error);
    return EXIT_FAILURE;
}
