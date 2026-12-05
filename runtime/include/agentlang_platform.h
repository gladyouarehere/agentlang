#ifndef AGENTLANG_PLATFORM_H
#define AGENTLANG_PLATFORM_H

#include "agentlang_rt.h"
#include "agentlang_json.h"

typedef struct {
    const char *mode, *type;
} al_platform_param_t;

typedef struct al_platform_import {
    const char *name, *sig, *cap; /* NULL cap means pure. */
    al_fnptr_t fn;
    const char *doc;
    const al_platform_param_t *params; /* NULL or terminated by a null mode. */
    const char *ret;
    bool run_once;
} al_platform_import_t;

const al_platform_import_t *al_platform_imports(size_t *count);
const char *const *al_platform_caps(size_t *count);
const char *al_platform_cap_doc(const char *name);
bool al_platform_write_manifest(al_json_t *json);

typedef struct {
    const char *code, *name, *expected_sig, *actual_sig;
} al_platform_error_t;

/* Resolve into a candidate's own slots. Use them only on success. Error strings
 * borrow from the registry and wanted; expected_sig is NULL for an unknown name. */
bool al_platform_resolve(const al_import_t *wanted, uint32_t wanted_count,
                         const char *const *granted, uint32_t granted_count,
                         bool allow_run_once, al_fnptr_t *slots_out, al_platform_error_t *err);

/* Log (DESIGN.md §8.5). The al_log_* providers never call the sink: each
 * appends one typed record to a fixed 64 KiB buffer of the calling thread. The
 * first record that does not fit is dropped and counted, and so is every later
 * record until the next flush, so the delivered records are a gap-free prefix of
 * the issued ones. A record is committed atomically with respect to a nonlocal
 * exit (a trap), so an interrupted call leaves no partial record. */
typedef void (*al_platform_log_sink_t)(void *user, const char *bytes, size_t len);

/* Configure the process-wide sink before starting cells or while quiescent;
 * NULL restores stderr. The sink receives one record per call, without its
 * terminating newline, and is called only from al_platform_log_flush. */
void al_platform_set_log_sink(al_platform_log_sink_t fn, void *user);

/* Host side, never from cell code: deliver the calling thread's buffered
 * records in order through the sink (integers as "%" PRId64, floats as "%.*g"
 * with DBL_DECIMAL_DIG), then, if any were dropped, one record
 * "agentlang: <N> log records dropped"; then empty the buffer and reset the
 * count. al_host_run_guarded calls it after every guarded activation, whatever
 * its outcome, before the host acts on that outcome. */
void al_platform_log_flush(void);

/* Standard output of the program (DESIGN.md §10.6.1). al_stdout_line stages an
 * output record in the same buffer, under the same budget and prefix rule, as a
 * log record; al_platform_log_flush writes it, in issue order, as its bytes
 * followed by "\n" to this descriptor (default STDOUT_FILENO) with write(2),
 * ignoring failures. Set it before starting cells or while quiescent. */
void al_platform_set_output_fd(int fd);
/* Binary application stderr, independent of the host's diagnostic stream. */
void al_platform_set_stderr_fd(int fd);

/* Program arguments (DESIGN.md §10.6.5): the host's --arg values in order, read by the
 * al_arg_count, al_arg_len and al_arg_byte providers under the `args` capability. values must
 * stay valid while cells run (argv does). Host side, before starting cells; false when out of
 * memory, keeping the previous arguments. */
bool al_platform_set_args(size_t count, const char *const *values);

/* Clock. al_clock_now_ns returns a process-wide published reading of
 * CLOCK_MONOTONIC (a lock-free load, never a system call or a trap). This
 * publishes and returns the calling thread's sample; a later sample from
 * another thread is never overwritten. On clock failure it returns the last
 * published reading. The host refreshes before every activation and at least
 * every millisecond during one; the clock reads 0 before the first refresh. */
uint64_t al_platform_clock_refresh(void);

#endif
