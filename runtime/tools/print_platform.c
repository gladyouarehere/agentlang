#include "agentlang_json.h"
#include "agentlang_platform.h"
#include "agentlang_rt.h"

#include <stdio.h>
#include <stdlib.h>

static bool string_field(al_json_t *json, const char *key, const char *value) {
    return al_json_key(json, key) && al_json_string(json, value);
}

static bool write_import(al_json_t *json, const al_platform_import_t *import) {
    return al_json_object_begin(json) &&
           string_field(json, "name", import->name) &&
           string_field(json, "sig", import->sig) &&
           al_json_key(json, "cap") &&
           (import->cap ? al_json_string(json, import->cap) : al_json_null(json)) &&
           al_json_key(json, "params") && al_json_array_begin(json) &&
           (!import->param_mode ||
            (al_json_object_begin(json) &&
             string_field(json, "mode", import->param_mode) &&
             string_field(json, "type", import->param_type) &&
             al_json_object_end(json))) &&
           al_json_array_end(json) &&
           string_field(json, "ret", import->ret) &&
           string_field(json, "doc", import->doc) &&
           al_json_object_end(json);
}

static bool write_manifest(al_json_t *json) {
    size_t cap_count, import_count;
    const char *const *caps = al_platform_caps(&cap_count);
    const al_platform_import_t *imports = al_platform_imports(&import_count);

    if (!(al_json_object_begin(json) && string_field(json, "platform", "agentlang-host") &&
          al_json_key(json, "abi_version") && al_json_u64(json, AL_RT_ABI_VERSION) &&
          al_json_key(json, "caps") && al_json_array_begin(json))) return false;
    for (size_t i = 0; i < cap_count; ++i) {
        if (!(al_json_object_begin(json) && string_field(json, "name", caps[i]) &&
              string_field(json, "doc", al_platform_cap_doc(caps[i])) &&
              al_json_object_end(json))) return false;
    }
    if (!(al_json_array_end(json) && al_json_key(json, "imports") &&
          al_json_array_begin(json))) return false;
    for (size_t i = 0; i < import_count; ++i) {
        if (!write_import(json, &imports[i])) return false;
    }
    return al_json_array_end(json) && al_json_object_end(json);
}

int main(void) {
    al_json_t json = {0};
    const char *error = NULL;
    if (!write_manifest(&json)) {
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
