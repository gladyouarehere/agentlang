#define _XOPEN_SOURCE 700
#include "agentlang_platform.h"

#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static uint64_t al_clock_now_ns(al_ctx_t *ctx)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        al_trap(ctx, AL_TRAP_INVALID_STATE, 0);
    return (uint64_t)ts.tv_sec * UINT64_C(1000000000) + (uint64_t)ts.tv_nsec;
}

static void stderr_sink(void *user, const char *bytes, size_t len)
{
    (void)user;
    flockfile(stderr);
    if (len != 0) fwrite(bytes, 1, len, stderr);
    fputc('\n', stderr);
    funlockfile(stderr);
}

static al_platform_log_sink_t log_sink = stderr_sink;
static void *sink_user;

void al_platform_set_log_sink(al_platform_log_sink_t fn, void *user)
{
    log_sink = fn ? fn : stderr_sink;
    sink_user = user;
}

static void al_log_str(al_ctx_t *ctx, al_str_t str)
{
    (void)ctx;
    log_sink(sink_user, str.ptr, str.len);
}

static void al_log_i64(al_ctx_t *ctx, int64_t n)
{
    char buf[32];
    int len = snprintf(buf, sizeof buf, "%" PRId64, n);
    if (len < 0 || (size_t)len >= sizeof buf) al_trap(ctx, AL_TRAP_INVALID_STATE, 0);
    log_sink(sink_user, buf, (size_t)len);
}

static void al_log_f64(al_ctx_t *ctx, double x)
{
    char buf[64];
    int len = snprintf(buf, sizeof buf, "%.*g", DBL_DECIMAL_DIG, x);
    if (len < 0 || (size_t)len >= sizeof buf) al_trap(ctx, AL_TRAP_INVALID_STATE, 0);
    log_sink(sink_user, buf, (size_t)len);
}

#define MATH_PROVIDER(op) \
    static float al_##op##_f32(al_ctx_t *ctx, float x) \
    { (void)ctx; return op##f(x); } \
    static double al_##op##_f64(al_ctx_t *ctx, double x) \
    { (void)ctx; return op(x); }
MATH_PROVIDER(sqrt)
MATH_PROVIDER(floor)
MATH_PROVIDER(ceil)

#define LOG_IMPORT(type, param, mode, doc) \
    {"al_log_" #type, "fn al_log_" #type "(" param ") caps [log] -> void", "log", \
     (al_fnptr_t)al_log_##type, doc, mode, #type, "void"}
#define MATH_IMPORT(op, type, doc) \
    {"al_" #op "_" #type, "fn al_" #op "_" #type "(" #type ") -> " #type, NULL, \
     (al_fnptr_t)al_##op##_##type, doc, "value", #type, #type}

static const al_platform_import_t imports[] = {
    {"al_clock_now_ns", "fn al_clock_now_ns() caps [clock] -> u64", "clock",
     (al_fnptr_t)al_clock_now_ns, "Read monotonic time in nanoseconds.", NULL, NULL, "u64"},
    LOG_IMPORT(str, "in str", "in", "Write a UTF-8 log record."),
    LOG_IMPORT(i64, "i64", "value", "Write a signed integer log record."),
    LOG_IMPORT(f64, "f64", "value", "Write a floating-point log record."),
    MATH_IMPORT(sqrt, f32, "Return the square root."),
    MATH_IMPORT(floor, f32, "Round down to an integer."),
    MATH_IMPORT(ceil, f32, "Round up to an integer."),
    MATH_IMPORT(sqrt, f64, "Return the square root."),
    MATH_IMPORT(floor, f64, "Round down to an integer."),
    MATH_IMPORT(ceil, f64, "Round up to an integer."),
};

static const char *const caps[] = {"clock", "log"};

const al_platform_import_t *al_platform_imports(size_t *count)
{
    *count = sizeof imports / sizeof imports[0];
    return imports;
}

const char *const *al_platform_caps(size_t *count)
{
    *count = sizeof caps / sizeof caps[0];
    return caps;
}

const char *al_platform_cap_doc(const char *name)
{
    if (strcmp(name, "clock") == 0) return "Read the monotonic clock.";
    if (strcmp(name, "log") == 0) return "Write to the host log sink.";
    return NULL;
}

static bool same(const char *a, const char *b)
{
    return a == b || (a && b && strcmp(a, b) == 0);
}

bool al_platform_resolve(const al_import_t *wanted, uint32_t wanted_count,
                         const char *const *granted, uint32_t granted_count,
                         al_fnptr_t *slots_out, al_platform_error_t *err)
{
    for (uint32_t i = 0; i < wanted_count; ++i) {
        const al_import_t *w = &wanted[i];
        const al_platform_import_t *p = NULL;
        for (size_t j = 0; j < sizeof imports / sizeof imports[0]; ++j) {
            if (same(imports[j].name, w->name)) { p = &imports[j]; break; }
        }
        const char *code = NULL;
        if (!p || !same(p->sig, w->sig) || !same(p->cap, w->cap)) {
            code = "E_IMPORT_UNAVAILABLE";
        } else if (p->cap) {
            uint32_t j = 0;
            while (j < granted_count && !same(p->cap, granted[j])) ++j;
            if (j == granted_count) code = "E_CAP_NOT_GRANTED";
        }
        if (code) {
            if (err) *err = (al_platform_error_t){code, w->name, p ? p->sig : NULL, w->sig};
            return false;
        }
        slots_out[i] = p->fn;
    }
    return true;
}
