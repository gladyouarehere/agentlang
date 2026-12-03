#ifndef AGENTLANG_PLATFORM_H
#define AGENTLANG_PLATFORM_H

#include "agentlang_rt.h"

typedef struct al_platform_import {
    const char *name, *sig, *cap; /* NULL cap means pure. */
    al_fnptr_t fn;
    const char *doc;
    const char *param_mode, *param_type, *ret; /* Base imports take zero or one parameter. */
} al_platform_import_t;

const al_platform_import_t *al_platform_imports(size_t *count);
const char *const *al_platform_caps(size_t *count);
const char *al_platform_cap_doc(const char *name);

typedef struct {
    const char *code, *name, *expected_sig, *actual_sig;
} al_platform_error_t;

/* Resolve into a candidate's own slots. Use them only on success. Error strings
 * borrow from the registry and wanted; expected_sig is NULL for an unknown name. */
bool al_platform_resolve(const al_import_t *wanted, uint32_t wanted_count,
                         const char *const *granted, uint32_t granted_count,
                         al_fnptr_t *slots_out, al_platform_error_t *err);

/* One counted record per call, without its terminating newline. Configure the
 * process-wide sink before starting cells or while quiescent; NULL restores stderr. */
typedef void (*al_platform_log_sink_t)(void *user, const char *bytes, size_t len);
void al_platform_set_log_sink(al_platform_log_sink_t fn, void *user);

#endif
