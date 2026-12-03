#define _XOPEN_SOURCE 700
#include "agentlang_rt.h"
#include "agentlang_host_base.h"
#include <assert.h>
#include <math.h>
#include <setjmp.h>
#include <string.h>

static jmp_buf guard;
static uint32_t trapped, at_site, polls;
enum { SITE = 23 };

static void trap(al_ctx_t *ctx, uint32_t code, uint32_t site) {
    (void)ctx;
    trapped = code;
    at_site = site;
    longjmp(guard, 1);
}

static void poll(al_ctx_t *ctx, uint32_t site) {
    assert(site == SITE);
    ++polls;
    atomic_store(&ctx->poll, 0);
}

static const al_host_api_t api = {
    .abi_version = AL_RT_ABI_VERSION, .api_size = sizeof(al_host_api_t),
    .trap = trap, .safepoint = poll,
};
static al_ctx_t ctx = { .api = &api };

#define EXPECT_TRAP(code, expr) do { \
    trapped = at_site = 0; \
    if (setjmp(guard) == 0) { (void)(expr); assert(!"expected " #code); } \
    assert(trapped == AL_TRAP_##code && at_site == SITE); \
} while (0)

#define COMMON(T, LO, HI, BITS) do { \
    assert(al_add_##T(&ctx, HI, 0, SITE) == HI); \
    EXPECT_TRAP(INT_OVERFLOW, al_add_##T(&ctx, HI, 1, SITE)); \
    assert(al_sub_##T(&ctx, LO, 0, SITE) == LO); \
    EXPECT_TRAP(INT_OVERFLOW, al_sub_##T(&ctx, LO, 1, SITE)); \
    assert(al_mul_##T(&ctx, HI, 1, SITE) == HI); \
    EXPECT_TRAP(INT_OVERFLOW, al_mul_##T(&ctx, HI, HI, SITE)); \
    EXPECT_TRAP(DIV_ZERO, al_div_##T(&ctx, HI, 0, SITE)); \
    EXPECT_TRAP(DIV_ZERO, al_rem_##T(&ctx, HI, 0, SITE)); \
    assert(al_div_##T(&ctx, 7, 3, SITE) == 2); \
    assert(al_rem_##T(&ctx, 7, 3, SITE) == 1); \
    EXPECT_TRAP(SHIFT_RANGE, al_shr_##T(&ctx, 1, BITS, SITE)); \
    EXPECT_TRAP(SHIFT_RANGE, al_shl_##T(&ctx, 1, BITS, SITE)); \
    assert(al_wrapping_add_##T(HI, 1) == LO); \
    assert(al_wrapping_sub_##T(LO, 1) == HI); \
    assert(al_wrapping_mul_##T(HI, HI) == 1); \
    assert(al_and_##T(5, 6) == 4 && al_or_##T(5, 6) == 7 && al_xor_##T(5, 6) == 3); \
    assert(al_cast_u64_to_##T(&ctx, HI, SITE) == HI); \
    assert(al_cast_i64_to_##T(&ctx, LO, SITE) == LO); \
    /* Both infinities and all NaNs must fail before any C float-to-int cast. */ \
    EXPECT_TRAP(CAST_RANGE, al_cast_f64_to_##T(&ctx, NAN, SITE)); \
    EXPECT_TRAP(CAST_RANGE, al_cast_f32_to_##T(&ctx, INFINITY, SITE)); \
    EXPECT_TRAP(CAST_RANGE, al_cast_f64_to_##T(&ctx, -INFINITY, SITE)); \
} while (0)

#define SIGNED(T, LO, HI, BITS, POWER, BELOW) do { \
    COMMON(T, LO, HI, BITS); \
    EXPECT_TRAP(INT_OVERFLOW, al_add_##T(&ctx, LO, -1, SITE)); \
    EXPECT_TRAP(INT_OVERFLOW, al_sub_##T(&ctx, HI, -1, SITE)); \
    EXPECT_TRAP(INT_OVERFLOW, al_mul_##T(&ctx, LO, -1, SITE)); \
    EXPECT_TRAP(INT_OVERFLOW, al_div_##T(&ctx, LO, -1, SITE)); \
    EXPECT_TRAP(INT_OVERFLOW, al_neg_##T(&ctx, LO, SITE)); \
    assert(al_neg_##T(&ctx, HI, SITE) == -HI); \
    assert(al_rem_##T(&ctx, LO, -1, SITE) == 0); \
    assert(al_rem_##T(&ctx, -7, 3, SITE) == -1); \
    assert(al_shl_##T(&ctx, 1, BITS-1, SITE) == LO); \
    assert(al_shr_##T(&ctx, LO, BITS-1, SITE) == -1); \
    assert(al_not_##T(0) == -1 && al_and_##T(-1, 5) == 5); \
    EXPECT_TRAP(CAST_RANGE, al_cast_u64_to_##T(&ctx, (uint64_t)(HI)+1, SITE)); \
    assert(al_trunc_u64_to_##T(UINT64_MAX) == -1); \
    assert(al_trunc_i64_to_##T(-2) == -2); \
    assert(al_cast_f64_to_##T(&ctx, -(POWER), SITE) == LO); \
    assert(al_cast_f32_to_##T(&ctx, -(POWER), SITE) == LO); \
    EXPECT_TRAP(CAST_RANGE, al_cast_f64_to_##T(&ctx, BELOW, SITE)); \
    EXPECT_TRAP(CAST_RANGE, al_cast_f32_to_##T(&ctx, POWER, SITE)); \
} while (0)

#define UNSIGNED(T, HI, BITS, POWER) do { \
    COMMON(T, 0, HI, BITS); \
    assert(al_shl_##T(&ctx, HI, BITS-1, SITE) == (UINT64_C(1) << (BITS-1))); \
    assert(al_shr_##T(&ctx, HI, BITS-1, SITE) == 1); \
    assert(al_not_##T(0) == HI); \
    EXPECT_TRAP(CAST_RANGE, al_cast_i64_to_##T(&ctx, -1, SITE)); \
    assert(al_trunc_i64_to_##T(-1) == HI); \
    assert(al_trunc_u64_to_##T(UINT64_MAX) == HI); \
    assert(al_cast_f64_to_##T(&ctx, -0.75, SITE) == 0); \
    assert(al_cast_f32_to_##T(&ctx, 1.75f, SITE) == 1); \
    EXPECT_TRAP(CAST_RANGE, al_cast_f32_to_##T(&ctx, -1.0f, SITE)); \
    EXPECT_TRAP(CAST_RANGE, al_cast_f64_to_##T(&ctx, POWER, SITE)); \
} while (0)

static void numbers(void) {
    SIGNED(i8, INT8_MIN, INT8_MAX, 8, 0x1p7, -129.0);
    SIGNED(i16, INT16_MIN, INT16_MAX, 16, 0x1p15, -32769.0);
    SIGNED(i32, INT32_MIN, INT32_MAX, 32, 0x1p31, -2147483649.0);
    SIGNED(i64, INT64_MIN, INT64_MAX, 64, 0x1p63, -0x1.0000000000001p63);
    UNSIGNED(u8, UINT8_MAX, 8, 0x1p8);
    UNSIGNED(u16, UINT16_MAX, 16, 0x1p16);
    UNSIGNED(u32, UINT32_MAX, 32, 0x1p32);
    UNSIGNED(u64, UINT64_MAX, 64, 0x1p64);
    EXPECT_TRAP(CAST_RANGE, al_cast_u64_to_u8(&ctx, 256, SITE));
    EXPECT_TRAP(CAST_RANGE, al_cast_i64_to_i32(&ctx, INT64_MIN, SITE));
    assert(al_cast_f64_to_i8(&ctx, -128.75, SITE) == -128);
    assert(al_cast_f64_to_i32(&ctx, 2147483647.0, SITE) == INT32_MAX);
    EXPECT_TRAP(CAST_RANGE, al_cast_f64_to_i32(&ctx, 2147483648.0, SITE));
    assert(al_cast_f64_to_u64(&ctx, 0x1.fffffffffffffp63, SITE) == UINT64_MAX-2047);
    assert(al_trunc_i64_to_i8(-129) == 127 && al_trunc_u64_to_i8(255) == -1);
    EXPECT_TRAP(CAST_RANGE, al_cast_u32_to_enum(&ctx, 3, 3, SITE));
    assert(al_cast_u32_to_enum(&ctx, 2, 3, SITE) == 2);
    UNSIGNED(usize, SIZE_MAX, 64, 0x1p64);
    assert(al_cast_i64_to_f32(INT64_MIN) == -0x1p63f);
    assert(al_cast_u64_to_f64(UINT64_MAX) == 0x1p64);
    assert(al_cast_f64_to_f32(1.5) == 1.5f && al_cast_f32_to_f64(-1.5f) == -1.5);
    assert(al_cast_bool_to_u8(true) == 1 && al_cast_bool_to_i64(false) == 0);
    assert(al_cast_enum_to_u32(2) == 2);
}

static void places(void) {
    uint32_t slots[] = {11, 22, 33}, gens[] = {1, 3, 2};
    al_arena_t a = { .slots = slots, .gens = gens, .cap = 3, .high = 3, .len = 2,
                     .stride = sizeof slots[0], .align = _Alignof(uint32_t), .free_head = 2 };
    al_handle_t h = {1, 3};
    assert(al_arena_slot(&a, 1) == &slots[1] && al_arena_live(&a, h));
    assert(al_arena_at(&ctx, &a, h, SITE) == &slots[1]);
    h.gen = 1;
    EXPECT_TRAP(STALE_HANDLE, al_arena_at(&ctx, &a, h, SITE));
    static const al_handle_t vacant = {2, 2}, past_end = {UINT32_MAX, 1};
    assert(!al_arena_live(&a, vacant) && !al_arena_live(&a, past_end));
    EXPECT_TRAP(INDEX_OOB, al_index(&ctx, SIZE_MAX, 3, SITE));
    EXPECT_TRAP(INDEX_OOB, al_index(&ctx, 3, 3, SITE));
    assert(al_index(&ctx, 2, 3, SITE) == 2);
}

int main(void) {
    al_stack_check(&ctx, SITE);
    ctx.stack_limit = UINTPTR_MAX;
    if (setjmp(guard) == 0) { al_stack_check(&ctx, SITE); assert(!"expected stack trap"); }
    assert(trapped == AL_TRAP_STACK_OVERFLOW && at_site == SITE);
    ctx.stack_limit = 0;
    al_stack_check(&ctx, SITE);
    al_safepoint(&ctx, SITE);
    assert(!polls);
    atomic_store(&ctx.poll, AL_POLL_INTERRUPT);
    al_safepoint(&ctx, SITE);
    assert(polls == 1 && !atomic_load(&ctx.poll));
    assert(strcmp(al_trap_name(AL_TRAP_INVALID_STATE), "TRAP_INVALID_STATE") == 0);
    numbers();
    places();
    return 0;
}
