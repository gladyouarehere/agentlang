#define _XOPEN_SOURCE 700
#include "agentlang_platform.h"
#include <assert.h>
#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { CEIL_F64, SQRT_F32, FLOOR_F64, CEIL_F32, SQRT_F64, FLOOR_F32 };
static const al_import_t math_imports[] = {
    [SQRT_F32] = {"al_sqrt_f32", "fn al_sqrt_f32(f32) -> f32", NULL},
    [FLOOR_F32] = {"al_floor_f32", "fn al_floor_f32(f32) -> f32", NULL},
    [CEIL_F32] = {"al_ceil_f32", "fn al_ceil_f32(f32) -> f32", NULL},
    [SQRT_F64] = {"al_sqrt_f64", "fn al_sqrt_f64(f64) -> f64", NULL},
    [FLOOR_F64] = {"al_floor_f64", "fn al_floor_f64(f64) -> f64", NULL},
    [CEIL_F64] = {"al_ceil_f64", "fn al_ceil_f64(f64) -> f64", NULL},
};

enum { LOG_STR, LOG_I64, LOG_F64 };
static const al_import_t log_imports[] = {
    [LOG_STR] = {"al_log_str", "fn al_log_str(in str) caps [log] -> void", "log"},
    [LOG_I64] = {"al_log_i64", "fn al_log_i64(i64) caps [log] -> void", "log"},
    [LOG_F64] = {"al_log_f64", "fn al_log_f64(f64) caps [log] -> void", "log"},
};

static al_platform_error_t reject(const al_import_t *wanted, const char *const *grants,
                                  uint32_t count, const char *code) {
    al_fnptr_t slot = NULL;
    al_platform_error_t err = {0};
    assert(!al_platform_resolve(wanted, 1, grants, count, &slot, &err));
    assert(err.code && strcmp(err.code, code) == 0);
    assert(err.name && strcmp(err.name, wanted->name) == 0);
    return err;
}

static void diagnostics(void) {
    const char *const grants[] = {"log", "clock"};
    const al_import_t *log = &log_imports[LOG_STR], *pure = &math_imports[SQRT_F32];
    const struct { al_import_t wanted; const char *expected; } cases[] = {
        {{"al_sin_f64", "fn al_sin_f64(f64) -> f64", NULL}, NULL},
        {{log->name, "fn al_log_str(in str) caps [log] ->\tvoid", log->cap}, log->sig},
        {{log->name, log->sig, "clock"}, log->sig},
        {{log->name, log->sig, NULL}, log->sig},
        {{pure->name, pure->sig, "log"}, pure->sig},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        const al_platform_error_t err = reject(&cases[i].wanted, grants, 2, "E_IMPORT_UNAVAILABLE");
        const char *expected = cases[i].expected;
        assert(expected ? err.expected_sig && strcmp(err.expected_sig, expected) == 0
                        : !err.expected_sig);
        assert(err.actual_sig && strcmp(err.actual_sig, cases[i].wanted.sig) == 0);
    }
}

#define CHECK_MATH(T, W, MIN, MAX, EDGE, ROOT_TWO, ROOT_MIN, ROOT_MAX) do { \
    T (*sqrt_slot)(al_ctx_t *, T) = (T (*)(al_ctx_t *, T))ctx.imports[SQRT_##W]; \
    T (*floor_slot)(al_ctx_t *, T) = (T (*)(al_ctx_t *, T))ctx.imports[FLOOR_##W]; \
    T (*ceil_slot)(al_ctx_t *, T) = (T (*)(al_ctx_t *, T))ctx.imports[CEIL_##W]; \
    T (*const unary[])(al_ctx_t *, T) = {sqrt_slot, floor_slot, ceil_slot}; \
    for (size_t i = 0; i < sizeof unary / sizeof unary[0]; ++i) { \
        T pos_zero = unary[i](&ctx, (T)0.0), neg_zero = unary[i](&ctx, (T)-0.0); \
        assert(pos_zero == 0 && !signbit(pos_zero)); \
        assert(neg_zero == 0 && signbit(neg_zero)); \
        assert(unary[i](&ctx, INFINITY) == INFINITY); \
        assert(isnan(unary[i](&ctx, NAN))); \
    } \
    assert(sqrt_slot(&ctx, (T)2.0) == (ROOT_TWO)); \
    assert(sqrt_slot(&ctx, MIN) == (ROOT_MIN)); \
    assert(sqrt_slot(&ctx, MAX) == (ROOT_MAX)); \
    assert(isnan(sqrt_slot(&ctx, -MIN))); \
    assert(isnan(sqrt_slot(&ctx, -INFINITY))); \
    assert(floor_slot(&ctx, -INFINITY) == -INFINITY); \
    assert(ceil_slot(&ctx, -INFINITY) == -INFINITY); \
    assert(floor_slot(&ctx, MAX) == MAX && floor_slot(&ctx, -MAX) == -MAX); \
    assert(ceil_slot(&ctx, MAX) == MAX && ceil_slot(&ctx, -MAX) == -MAX); \
    assert(floor_slot(&ctx, EDGE) == (EDGE) - (T)0.5); \
    assert(ceil_slot(&ctx, EDGE) == (EDGE) + (T)0.5); \
    assert(floor_slot(&ctx, -EDGE) == -(EDGE) - (T)0.5); \
    assert(ceil_slot(&ctx, -EDGE) == -(EDGE) + (T)0.5); \
    T lo = floor_slot(&ctx, MIN), hi = ceil_slot(&ctx, -MIN); \
    assert(lo == 0 && !signbit(lo)); \
    assert(hi == 0 && signbit(hi)); \
    assert(floor_slot(&ctx, -MIN) == -1 && ceil_slot(&ctx, MIN) == 1); \
} while (0)

static void pure_math(void) {
    al_fnptr_t slots[sizeof math_imports / sizeof math_imports[0]] = {0};
    al_ctx_t ctx = {.imports = slots};
    al_platform_error_t err = {0};
    assert(al_platform_resolve(math_imports, sizeof slots / sizeof slots[0], NULL, 0, slots, &err));
    /* The largest positive fractional inputs still round in opposite directions. */
    CHECK_MATH(float, F32, FLT_TRUE_MIN, FLT_MAX, 0x1.fffffep22f,
               0x1.6a09e6p0f, 0x1.6a09e6p-75f, 0x1.fffffep63f);
    CHECK_MATH(double, F64, DBL_TRUE_MIN, DBL_MAX, 0x1.fffffffffffffp51,
               0x1.6a09e667f3bcdp0, 0x1p-537, 0x1.fffffffffffffp511);
}

typedef struct {
    size_t calls, len;
    char bytes[64];
} capture_t;

static void capture_log(void *user, const char *bytes, size_t len) {
    capture_t *capture = user;
    assert(len < sizeof capture->bytes);
    if (len) memcpy(capture->bytes, bytes, len);
    capture->bytes[len] = '\0';
    capture->len = len;
    ++capture->calls;
}

static uint64_t monotonic_ns(void) {
    struct timespec now;
    assert(clock_gettime(CLOCK_MONOTONIC, &now) == 0);
    return (uint64_t)now.tv_sec * UINT64_C(1000000000) + (uint64_t)now.tv_nsec;
}

static void grant_contexts(void) {
    const char clock[] = "clock", name[] = "al_clock_now_ns";
    const char sig[] = "fn al_clock_now_ns() caps [clock] -> u64";
    const al_import_t clock_import = {name, sig, clock};
    const char *const clock_grants[] = {clock}, *const log_grants[] = {"log"};
    al_fnptr_t clock_slot = NULL, log_slots[sizeof log_imports / sizeof log_imports[0]] = {0};
    al_ctx_t clock_ctx = {.imports = &clock_slot}, log_ctx = {.imports = log_slots};
    al_platform_error_t err = {0};

    reject(&clock_import, NULL, 0, "E_CAP_NOT_GRANTED");
    assert(al_platform_resolve(&clock_import, 1, clock_grants, 1, &clock_slot, &err));
    reject(&log_imports[LOG_STR], clock_grants, 1, "E_CAP_NOT_GRANTED");
    assert(al_platform_resolve(log_imports, sizeof log_slots / sizeof log_slots[0],
                               log_grants, 1, log_slots, &err));
    reject(&log_imports[LOG_STR], clock_grants, 1, "E_CAP_NOT_GRANTED");
    reject(&clock_import, log_grants, 1, "E_CAP_NOT_GRANTED");

    uint64_t (*clock_now)(al_ctx_t *) = (uint64_t (*)(al_ctx_t *))clock_ctx.imports[0];
    uint64_t before = monotonic_ns();
    uint64_t now = clock_now(&clock_ctx);
    assert(before <= now && now <= monotonic_ns());

    void (*log_str)(al_ctx_t *, al_str_t) = (void (*)(al_ctx_t *, al_str_t))log_ctx.imports[LOG_STR];
    void (*log_i64)(al_ctx_t *, int64_t) = (void (*)(al_ctx_t *, int64_t))log_ctx.imports[LOG_I64];
    void (*log_f64)(al_ctx_t *, double) = (void (*)(al_ctx_t *, double))log_ctx.imports[LOG_F64];
    const char bytes[] = {'a', '\0', 'b', 'x'};
    const char integer[] = "-9223372036854775808";
    capture_t log = {0};
    al_platform_set_log_sink(capture_log, &log);
    log_str(&log_ctx, (al_str_t){bytes, 3});
    assert(log.calls == 1 && log.len == 3 && memcmp(log.bytes, bytes, 3) == 0);
    log_str(&log_ctx, (al_str_t){bytes, 0});
    assert(log.calls == 2 && log.len == 0);
    log_i64(&log_ctx, INT64_MIN);
    assert(log.calls == 3 && log.len == sizeof integer - 1);
    assert(memcmp(log.bytes, integer, sizeof integer - 1) == 0);
    log_f64(&log_ctx, -1.25);
    al_platform_set_log_sink(NULL, NULL);
    char *end;
    assert(log.calls == 4 && strtod(log.bytes, &end) == -1.25 && end == log.bytes + log.len);
}

int main(void) {
    pure_math();
    grant_contexts();
    diagnostics();
    return 0;
}
