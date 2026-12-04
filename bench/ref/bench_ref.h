/* Interface of a hand-written C reference workload (bench/ref/<name>.c).
 *
 * Each reference is compiled on its own into a shared object and loaded by
 * bench/harness/bench_host.c with dlopen, so the compiler that builds the
 * reference cannot see the caller, the number of steps or the state contents:
 * the work of every step is done for real. The state is opaque to the harness
 * (state_size bytes, aligned to 64) and reached only through a pointer. */
#ifndef BENCH_REF_H
#define BENCH_REF_H

#include <stddef.h>
#include <stdint.h>

#define BENCH_REF_SYMBOL "bench_ref_describe"

enum { BENCH_RESULT_U64 = 1, BENCH_RESULT_F64 = 2 };

typedef struct bench_ref {
    const char *name;
    size_t state_size;
    void (*init)(void *state);
    void (*step)(void *state, double dt);
    int result_kind;          /* BENCH_RESULT_U64 or BENCH_RESULT_F64 */
    uint64_t (*result_u64)(const void *state);
    double (*result_f64)(const void *state);
} bench_ref_t;

__attribute__((visibility("default"))) const bench_ref_t *bench_ref_describe(void);

#endif
