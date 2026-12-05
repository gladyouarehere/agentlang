#define _XOPEN_SOURCE 700
#include "agentlang_platform.h"
#include "agentlang_native.h"

#include <errno.h>
#include <float.h>
#include <inttypes.h>
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* Every provider below is reachable from cell code, so its native stack use
 * must be boundable from machine code: no libc call except memcpy/memmove/
 * memset (which the production host defines with bounded code), no recursion,
 * no VLA and no indirect call. Formatting, stdio, the replaceable sink and the
 * system clock are confined to the host-side functions al_platform_log_flush
 * and al_platform_clock_refresh. */

/* ==== Clock ================================================================== */

static _Atomic uint64_t clock_published;

AL_SERVICE static uint64_t al_clock_now_ns(al_ctx_t *ctx)
{
    (void)ctx;
    return atomic_load_explicit(&clock_published, memory_order_acquire);
}

uint64_t al_platform_clock_refresh(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return atomic_load_explicit(&clock_published, memory_order_relaxed);
    uint64_t now = (uint64_t)ts.tv_sec * UINT64_C(1000000000) + (uint64_t)ts.tv_nsec;
    uint64_t old = atomic_load_explicit(&clock_published, memory_order_relaxed);
    while (old < now &&
           !atomic_compare_exchange_weak_explicit(&clock_published, &old, now,
                                                  memory_order_release, memory_order_relaxed)) {
    }
    return now;
}

/* ==== Log ==================================================================== */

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

/* Per-thread record buffer for one guarded activation (DESIGN.md §8.5): 64 KiB
 * in all, each record taking a 5-byte header (kind, then the payload length as a
 * native-endian uint32_t) followed by its payload: the string bytes, or the raw
 * 8-byte int64_t/double. Once a record has been dropped, every later record of
 * the activation is dropped too, so the delivered lines are a gap-free prefix. */
enum { LOG_CAPACITY = 64 * 1024, LOG_HEADER = 5 };
enum { LOG_REC_STR = 1, LOG_REC_I64, LOG_REC_F64, LOG_REC_OUT };

static _Thread_local struct {
    size_t used; /* committed bytes; updated last */
    uint64_t dropped;
    unsigned char bytes[LOG_CAPACITY];
} log_buf;

AL_SERVICE static unsigned char *log_begin(unsigned char kind, size_t len)
{
    size_t room = LOG_CAPACITY - log_buf.used;
    if (log_buf.dropped != 0 || room < LOG_HEADER || len > room - LOG_HEADER) {
        ++log_buf.dropped;
        return NULL;
    }
    unsigned char *p = log_buf.bytes + log_buf.used;
    uint32_t n = (uint32_t)len;
    p[0] = kind;
    memcpy(p + 1, &n, sizeof n);
    return p + LOG_HEADER;
}

AL_SERVICE static void log_commit(size_t len)
{
    /* A nonlocal exit before this store leaves only uncommitted bytes. */
    atomic_signal_fence(memory_order_release);
    log_buf.used += LOG_HEADER + len;
}

AL_SERVICE static void al_log_str(al_ctx_t *ctx, al_str_t str)
{
    (void)ctx;
    unsigned char *p = log_begin(LOG_REC_STR, str.len);
    if (p) {
        if (str.len != 0) memcpy(p, str.ptr, str.len);
        log_commit(str.len);
    }
}

/* println (DESIGN.md §10.6.1): one output record, staged like a log record. */
AL_SERVICE static void al_stdout_line(al_ctx_t *ctx, al_str_t str)
{
    (void)ctx;
    unsigned char *p = log_begin(LOG_REC_OUT, str.len);
    if (p) {
        if (str.len != 0) memcpy(p, str.ptr, str.len);
        log_commit(str.len);
    }
}

AL_SERVICE static void al_log_i64(al_ctx_t *ctx, int64_t n)
{
    (void)ctx;
    unsigned char *p = log_begin(LOG_REC_I64, sizeof n);
    if (p) {
        /* Keep scalar copies constant-width; no indexed copy from the cell stack. */
        memcpy(p, &n, sizeof n);
        log_commit(sizeof n);
    }
}

AL_SERVICE static void al_log_f64(al_ctx_t *ctx, double x)
{
    (void)ctx;
    unsigned char *p = log_begin(LOG_REC_F64, sizeof x);
    if (p) {
        memcpy(p, &x, sizeof x);
        log_commit(sizeof x);
    }
}

/* The program's standard output (DESIGN.md §10.6.1). Write failures are ignored. */
static int output_fd = STDOUT_FILENO;

void al_platform_set_output_fd(int fd)
{
    output_fd = fd;
}

static void write_all(int fd, const unsigned char *bytes, size_t len)
{
    while (len != 0) {
        ssize_t n = write(fd, bytes, len);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return;
        bytes += n;
        len -= (size_t)n;
    }
}

static void deliver_output(const unsigned char *bytes, size_t len)
{
    write_all(output_fd, bytes, len);
    write_all(output_fd, (const unsigned char *)"\n", 1);
}

static void deliver_formatted(const char *buf, int len, size_t cap)
{
    if (len >= 0 && (size_t)len < cap) log_sink(sink_user, buf, (size_t)len);
}

void al_platform_log_flush(void)
{
    const size_t used = log_buf.used;
    const uint64_t dropped = log_buf.dropped;
    size_t at = 0;
    while (used - at >= LOG_HEADER) {
        const unsigned char *p = log_buf.bytes + at;
        uint32_t n;
        memcpy(&n, p + 1, sizeof n);
        const unsigned char *payload = p + LOG_HEADER;
        char buf[64];
        if (p[0] == LOG_REC_STR) {
            log_sink(sink_user, (const char *)payload, n);
        } else if (p[0] == LOG_REC_OUT) {
            deliver_output(payload, n);
        } else if (p[0] == LOG_REC_I64) {
            int64_t v;
            memcpy(&v, payload, sizeof v);
            deliver_formatted(buf, snprintf(buf, sizeof buf, "%" PRId64, v), sizeof buf);
        } else if (p[0] == LOG_REC_F64) {
            double v;
            memcpy(&v, payload, sizeof v);
            deliver_formatted(buf, snprintf(buf, sizeof buf, "%.*g", DBL_DECIMAL_DIG, v), sizeof buf);
        }
        at += LOG_HEADER + (size_t)n;
    }
    if (dropped != 0) {
        char buf[64];
        deliver_formatted(buf, snprintf(buf, sizeof buf, "agentlang: %" PRIu64 " log records dropped",
                                        dropped), sizeof buf);
    }
    log_buf.used = 0;
    log_buf.dropped = 0;
}

/* ==== Math =================================================================== */

/* floor/ceil on the IEEE representation: bit-exact with C floor/ceil for every
 * non-NaN input (signed zeros preserved), and a NaN for a NaN. */
AL_SERVICE static float bits_to_f32(uint32_t u)
{
    float x;
    memcpy(&x, &u, sizeof x);
    return x;
}

AL_SERVICE static double bits_to_f64(uint64_t u)
{
    double x;
    memcpy(&x, &u, sizeof x);
    return x;
}

/* up selects ceil; otherwise floor. */
AL_SERVICE static float round_f32(float x, bool up)
{
    uint32_t u;
    memcpy(&u, &x, sizeof u);
    const bool neg = (u >> 31) != 0;
    const int e = (int)((u >> 23) & 0xffu) - 127;
    if (e >= 23) return x; /* integral, infinite or NaN */
    if (e < 0) {           /* |x| < 1 */
        if ((u << 1) == 0) return x;
        if (neg) return up ? -0.0f : -1.0f;
        return up ? 1.0f : 0.0f;
    }
    const uint32_t frac = UINT32_C(0x007fffff) >> e;
    if ((u & frac) == 0) return x;
    if (neg != up) u += frac; /* away from zero; a carry into the exponent is exact */
    return bits_to_f32(u & ~frac);
}

AL_SERVICE static double round_f64(double x, bool up)
{
    uint64_t u;
    memcpy(&u, &x, sizeof u);
    const bool neg = (u >> 63) != 0;
    const int e = (int)((u >> 52) & 0x7ffu) - 1023;
    if (e >= 52) return x;
    if (e < 0) {
        if ((u << 1) == 0) return x;
        if (neg) return up ? -0.0 : -1.0;
        return up ? 1.0 : 0.0;
    }
    const uint64_t frac = UINT64_C(0x000fffffffffffff) >> e;
    if ((u & frac) == 0) return x;
    if (neg != up) u += frac;
    return bits_to_f64(u & ~frac);
}

AL_SERVICE static float al_floor_f32(al_ctx_t *ctx, float x) { (void)ctx; return round_f32(x, false); }
AL_SERVICE static float al_ceil_f32(al_ctx_t *ctx, float x) { (void)ctx; return round_f32(x, true); }
AL_SERVICE static double al_floor_f64(al_ctx_t *ctx, double x) { (void)ctx; return round_f64(x, false); }
AL_SERVICE static double al_ceil_f64(al_ctx_t *ctx, double x) { (void)ctx; return round_f64(x, true); }

/* platform.o is compiled with -fno-math-errno, so these are single instructions. */
AL_SERVICE static float al_sqrt_f32(al_ctx_t *ctx, float x) { (void)ctx; return sqrtf(x); }
AL_SERVICE static double al_sqrt_f64(al_ctx_t *ctx, double x) { (void)ctx; return sqrt(x); }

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
    {"al_stdout_line", "fn al_stdout_line(in str) caps [stdout] -> void", "stdout",
     (al_fnptr_t)al_stdout_line, "Write a UTF-8 line to standard output.", "in", "str", "void"},
    MATH_IMPORT(sqrt, f32, "Return the square root."),
    MATH_IMPORT(floor, f32, "Round down to an integer."),
    MATH_IMPORT(ceil, f32, "Round up to an integer."),
    MATH_IMPORT(sqrt, f64, "Return the square root."),
    MATH_IMPORT(floor, f64, "Round down to an integer."),
    MATH_IMPORT(ceil, f64, "Round up to an integer."),
};

static const char *const caps[] = {"clock", "log", "stdout"};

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
    if (strcmp(name, "stdout") == 0) return "Write lines to the program's standard output.";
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
