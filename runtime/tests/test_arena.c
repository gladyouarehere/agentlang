#define _XOPEN_SOURCE 700
#include "agentlang_mem.h"

#include <assert.h>
#include <string.h>

static void expect_handle(al_handle_t h, uint32_t index, uint32_t gen)
{
    assert(h.index == index && h.gen == gen);
}

static void expect_domain(const al_domain_t *domain, size_t bytes, size_t count)
{
    assert(al_domain_bytes(domain) == bytes);
    assert(al_domain_count(domain) == count);
}

static al_handle_t put_u32(al_domain_t *domain, al_arena_t *a, uint32_t value)
{
    al_handle_t h;
    assert(al_arena_alloc_in(domain, a, &value, sizeof value, &h));
    return h;
}

static void expect_u32(const al_arena_t *a, al_handle_t h, uint32_t expected)
{
    uint32_t value;
    assert(al_arena_live(a, h));
    memcpy(&value, al_arena_slot(a, h.index), sizeof value);
    assert(value == expected);
}

static uint32_t rng_next(uint32_t *seed)
{
    *seed = *seed * UINT32_C(1664525) + UINT32_C(1013904223);
    return *seed >> 8;
}

static void test_model(void)
{
    enum { GROW_TO = 65, LIMIT = 80, STEPS = 3000 };
    struct { uint32_t gen, value, freed_at; } slots[LIMIT] = {0};
    al_handle_t history[STEPS];
    uint32_t seed = UINT32_C(0xe129337b), high = 0, len = 0, issued = 0;
    al_domain_t *domain = al_domain_create(0);
    assert(domain);
    al_arena_t arenas[2];
    for (size_t i = 0; i < 2; ++i)
        al_arena_init_in(&arenas[i], 4, 4);

    for (uint32_t step = 1; step <= STEPS; ++step) {
        uint32_t op = rng_next(&seed) % 4;
        if (step <= GROW_TO || (len < LIMIT && op < 2)) {
            uint32_t index = high, last_free = 0;
            // Find the latest free by timestamp, not by following arena links.
            for (uint32_t i = 0; i < high; ++i) {
                if (slots[i].freed_at > last_free) {
                    last_free = slots[i].freed_at;
                    index = i;
                }
            }
            if (index == high)
                ++high;
            assert(index < LIMIT);
            ++len;
            ++slots[index].gen;
            slots[index].value = rng_next(&seed) ^ (step << 24);
            slots[index].freed_at = 0;
            history[issued++] = (al_handle_t){index, slots[index].gen};
            for (size_t i = 0; i < 2; ++i) {
                al_handle_t h = put_u32(domain, &arenas[i], slots[index].value);
                expect_handle(h, index, slots[index].gen);
            }
        } else {
            al_handle_t h = history[rng_next(&seed) % issued];
            bool live = slots[h.index].gen == h.gen;
            for (size_t i = 0; i < 2; ++i) {
                assert(al_arena_live(&arenas[i], h) == live);
                if (op == 2)
                    assert(al_arena_free_in(&arenas[i], h) == live);
                else if (live)
                    expect_u32(&arenas[i], h, slots[h.index].value);
            }
            if (op == 2 && live) {
                ++slots[h.index].gen;
                slots[h.index].freed_at = step;
                --len;
            }
        }

        uint32_t cap = 8;
        while (cap < high)
            cap *= 2;
        for (size_t a = 0; a < 2; ++a) {
            assert(arenas[a].cap == cap && arenas[a].high == high && arenas[a].len == len);
            assert(!al_arena_live(&arenas[a], (al_handle_t){high, 1}));
            for (uint32_t i = 0; i < high; ++i) {
                uint32_t gen = slots[i].gen;
                assert(arenas[a].gens[i] == gen);
                if (gen & 1)
                    expect_u32(&arenas[a], (al_handle_t){i, gen}, slots[i].value);
                if (gen > 1)
                    assert(!al_arena_live(&arenas[a], (al_handle_t){i, gen - 1}));
                if (gen > 2)
                    assert(!al_arena_live(&arenas[a], (al_handle_t){i, gen - 2}));
            }
        }
    }

    for (size_t i = 0; i < 2; ++i)
        al_arena_destroy_in(domain, &arenas[i]);
    expect_domain(domain, 0, 0);
    al_domain_destroy(domain);
}

static void test_layouts(void)
{
    const uint32_t sizes[] = {1, 3, 4, 12, 4096};
    const uint32_t aligns[] = {1, 4, 8, 16};
    al_domain_t *domain = al_domain_create(0);
    assert(domain);
    for (size_t s = 0; s < sizeof sizes / sizeof sizes[0]; ++s) {
        for (size_t a = 0; a < sizeof aligns / sizeof aligns[0]; ++a) {
            uint32_t size = sizes[s], align = aligns[a];
            uint32_t slot_align = align < 4 ? 4 : align;
            uint32_t min_stride = size < 4 ? 4 : size;
            uint32_t stride = ((min_stride + slot_align - 1) / slot_align) * slot_align;
            al_arena_t arena;
            al_arena_init_in(&arena, size, align);
            assert(arena.stride == stride);
            unsigned char input[4096];
            al_handle_t handles[9];
            for (uint32_t i = 0; i < 9; ++i) {
                memset(input, (int)i + 1, size);
                assert(al_arena_alloc_in(domain, &arena, input, size, &handles[i]));
                expect_handle(handles[i], i, 1);
            }
            for (uint32_t i = 0; i < 9; ++i) {
                assert(al_arena_live(&arena, handles[i]));
                const unsigned char *slot = al_arena_slot(&arena, i);
                assert((uintptr_t)slot % slot_align == 0);
                memset(input, (int)i + 1, size);
                assert(memcmp(slot, input, size) == 0);
            }
            assert(al_arena_free_in(&arena, handles[3]));
            assert(!al_arena_live(&arena, handles[3]));
            assert(!al_arena_free_in(&arena, handles[3]));
            al_handle_t reused;
            memset(input, 0xa5, size);
            assert(al_arena_alloc_in(domain, &arena, input, size, &reused));
            expect_handle(reused, 3, 3);
            assert(!al_arena_live(&arena, handles[3]) && al_arena_live(&arena, reused));
            assert(memcmp(al_arena_slot(&arena, reused.index), input, size) == 0);
            expect_domain(domain, 16 * (stride + sizeof(uint32_t)), 2);
            al_arena_destroy_in(domain, &arena);
            expect_domain(domain, 0, 0);
        }
    }
    al_domain_destroy(domain);
}

static void test_retirement(void)
{
    al_domain_t *domain = al_domain_create(0);
    assert(domain);
    al_arena_t a;
    al_arena_init_in(&a, 4, 4);
    al_handle_t old = put_u32(domain, &a, 64);
    al_handle_t other = put_u32(domain, &a, 128);
    assert(al_arena_free_in(&a, other));
    a.gens[old.index] = UINT32_MAX - 2;
    al_handle_t last = {old.index, UINT32_MAX - 2};
    expect_u32(&a, last, 64);
    assert(al_arena_free_in(&a, last));
    assert(a.gens[old.index] == UINT32_MAX - 1 && a.len == 0);
    assert(!al_arena_live(&a, last) && !al_arena_free_in(&a, last));
    expect_handle(put_u32(domain, &a, 256), other.index, other.gen + 2);
    expect_handle(put_u32(domain, &a, 512), 2, 1);
    assert(a.gens[old.index] == UINT32_MAX - 1);
    assert(!al_arena_live(&a, old) && !al_arena_live(&a, last));
    al_arena_destroy_in(domain, &a);
    expect_domain(domain, 0, 0);
    al_domain_destroy(domain);
}

static void expect_same_arena(const al_arena_t *a, const al_arena_t *before)
{
    assert(a->slots == before->slots && a->gens == before->gens);
    assert(a->cap == before->cap && a->high == before->high && a->len == before->len);
    assert(a->free_head == before->free_head && a->stride == before->stride && a->align == before->align);
}

static void test_growth_failure(uint32_t old_cap, bool fail_second)
{
    size_t old_bytes = old_cap * (sizeof(uint64_t) + sizeof(uint32_t));
    uint32_t new_cap = old_cap == 0 ? 8 : 2 * old_cap;
    size_t slots_bytes = new_cap * sizeof(uint64_t);
    size_t new_bytes = slots_bytes + new_cap * sizeof(uint32_t);
    al_domain_t *domain = al_domain_create(old_bytes + new_bytes);
    assert(domain);
    al_arena_t a;
    al_arena_init_in(&a, 4, 8);
    for (uint32_t i = 0; i < old_cap; ++i)
        expect_handle(put_u32(domain, &a, 3 * i + 1), i, 1);

    // Leave too little room for slots, or enough for slots but not generations.
    size_t fill_bytes = fail_second ? 1 : new_bytes - slots_bytes + 1;
    unsigned char *fill = al_domain_alloc(domain, fill_bytes, 1);
    assert(fill);
    memset(fill, 0x7b, fill_bytes);
    size_t old_count = old_cap == 0 ? 0 : 2;
    al_arena_t before = a;
    uint32_t value = 99;
    al_handle_t h;
    assert(!al_arena_alloc_in(domain, &a, &value, sizeof value, &h));
    expect_same_arena(&a, &before);
    expect_domain(domain, old_bytes + fill_bytes, old_count + 1);
    for (size_t i = 0; i < fill_bytes; ++i)
        assert(fill[i] == 0x7b);
    for (uint32_t i = 0; i < old_cap; ++i)
        expect_u32(&a, (al_handle_t){i, 1}, 3 * i + 1);

    al_domain_free(domain, fill);
    if (old_cap > 0) {
        // The source slot must stay readable until growth copies the new element.
        const void *elem = al_arena_slot(&a, old_cap - 1);
        assert(al_arena_alloc_in(domain, &a, elem, sizeof value, &h));
        value = 3 * (old_cap - 1) + 1;
    } else {
        h = put_u32(domain, &a, value);
    }
    expect_handle(h, old_cap, 1);
    expect_u32(&a, h, value);
    assert(a.cap == new_cap && a.high == old_cap + 1 && a.len == old_cap + 1);
    for (uint32_t i = 0; i < old_cap; ++i)
        expect_u32(&a, (al_handle_t){i, 1}, 3 * i + 1);
    expect_domain(domain, new_bytes, 2);
    al_arena_destroy_in(domain, &a);
    expect_domain(domain, 0, 0);
    al_domain_destroy(domain);
}

static void test_clone(uint32_t size, uint32_t align, uint32_t stride, bool exact, bool fail_second)
{
    enum { SRC_SIZE = 12, SRC_STRIDE = 16, USED = 10, CAP = 16 };
    const uint32_t free_order[] = {2, 7, 4};
    al_domain_t *source_domain = al_domain_create(0);
    assert(source_domain);
    al_arena_t src;
    al_arena_init_in(&src, SRC_SIZE, 8);
    unsigned char input[31];
    al_handle_t handles[USED];
    for (uint32_t i = 0; i < USED; ++i) {
        memset(input, (int)i + 1, SRC_SIZE);
        assert(al_arena_alloc_in(source_domain, &src, input, SRC_SIZE, &handles[i]));
        expect_handle(handles[i], i, 1);
    }
    assert(al_arena_free_in(&src, handles[5]));
    assert(al_arena_alloc_in(source_domain, &src, input, SRC_SIZE, &handles[5]));
    expect_handle(handles[5], 5, 3);
    for (size_t i = 0; i < 3; ++i)
        assert(al_arena_free_in(&src, handles[free_order[i]]));

    al_arena_t src_before = src;
    unsigned char slots_before[CAP * SRC_STRIDE];
    uint32_t gens_before[CAP];
    assert(src.cap == CAP && src.stride == SRC_STRIDE);
    /* Spare payload is not state and must not be copied into a new domain. */
    memset(al_arena_slot(&src, USED), 0x5a, (CAP - USED) * SRC_STRIDE);
    memcpy(slots_before, src.slots, sizeof slots_before);
    memcpy(gens_before, src.gens, sizeof gens_before);

    size_t slots_bytes = CAP * stride;
    size_t gen_bytes = sizeof gens_before;
    size_t fill_bytes = fail_second ? 1 : gen_bytes + 1;
    al_domain_t *domain = al_domain_create(slots_bytes + gen_bytes);
    assert(domain);
    unsigned char *fill = al_domain_alloc(domain, fill_bytes, 1);
    assert(fill);
    memset(fill, 0x36, fill_bytes);
    al_arena_t dst;
    al_arena_init_in(&dst, 32, 32);
    al_arena_t dst_before = dst;
    bool ok = exact ? al_arena_clone_in(domain, &src, &dst)
                    : al_arena_clone_shape_in(domain, &src, &dst, size, align);
    assert(!ok);
    expect_same_arena(&dst, &dst_before);
    expect_same_arena(&src, &src_before);
    assert(memcmp(src.slots, slots_before, sizeof slots_before) == 0);
    assert(memcmp(src.gens, gens_before, gen_bytes) == 0);
    expect_domain(source_domain, sizeof slots_before + gen_bytes, 2);
    expect_domain(domain, fill_bytes, 1);
    for (size_t i = 0; i < fill_bytes; ++i)
        assert(fill[i] == 0x36);

    al_domain_free(domain, fill);
    ok = exact ? al_arena_clone_in(domain, &src, &dst)
               : al_arena_clone_shape_in(domain, &src, &dst, size, align);
    assert(ok);
    assert(dst.slots != src.slots && dst.gens != src.gens);
    assert(dst.cap == src.cap && dst.high == src.high && dst.len == src.len);
    assert(dst.free_head == src.free_head && dst.stride == stride);
    assert(memcmp(dst.gens, gens_before, gen_bytes) == 0);
    if (exact) {
        assert(dst.align == src.align);
        assert(memcmp(dst.slots, slots_before, USED * SRC_STRIDE) == 0);
        unsigned char zero[(CAP - USED) * SRC_STRIDE] = {0};
        assert(memcmp(al_arena_slot(&dst, USED), zero, sizeof zero) == 0);
    }
    for (uint32_t i = 0; i < USED; ++i) {
        bool live = (gens_before[i] & 1) != 0;
        assert(al_arena_live(&dst, handles[i]) == live);
        if (live) {
            unsigned char *slot = al_arena_slot(&dst, i);
            assert((uintptr_t)slot % align == 0);
            if (!exact) {
                for (uint32_t j = 0; j < size; ++j)
                    assert(slot[j] == 0);
            }
            slot[0] = 0xff;
        }
    }
    assert(!al_arena_live(&dst, (al_handle_t){5, 1}));
    assert(memcmp(src.slots, slots_before, sizeof slots_before) == 0);

    memset(input, 0x58, sizeof input);
    for (size_t j = 3; j > 0; --j) {
        al_handle_t original, copied;
        assert(al_arena_alloc_in(source_domain, &src, input, SRC_SIZE, &original));
        assert(al_arena_alloc_in(domain, &dst, input, size, &copied));
        expect_handle(original, free_order[j - 1], 3);
        expect_handle(copied, original.index, original.gen);
        assert(memcmp(al_arena_slot(&dst, copied.index), input, size) == 0);
        assert(!al_arena_live(&dst, handles[copied.index]));
    }
    expect_domain(domain, slots_bytes + gen_bytes, 2);
    al_arena_destroy_in(source_domain, &src);
    expect_domain(source_domain, 0, 0);
    al_domain_destroy(source_domain);
    assert(al_arena_live(&dst, handles[0]));
    assert(*(unsigned char *)al_arena_slot(&dst, handles[0].index) == 0xff);
    al_arena_destroy_in(domain, &dst);
    expect_domain(domain, 0, 0);
    al_domain_destroy(domain);
}

static void test_empty_and_overflow(void)
{
    al_domain_t *domain = al_domain_create(1);
    assert(domain);
    void *fill = al_domain_alloc(domain, 1, 1);
    assert(fill);
    al_arena_t src, dst, shape, expected, overflow;
    al_arena_init_in(&src, 3, 1);
    al_arena_init_in(&dst, 32, 32);
    al_arena_init_in(&shape, 32, 32);
    al_arena_init_in(&expected, 12, 8);
    assert(al_arena_clone_in(domain, &src, &dst));
    assert(al_arena_clone_shape_in(domain, &src, &shape, 12, 8));
    expect_same_arena(&dst, &src);
    expect_same_arena(&shape, &expected);
    expect_domain(domain, 1, 1);
    al_arena_destroy_in(domain, &src);
    al_arena_destroy_in(domain, &dst);
    al_arena_destroy_in(domain, &shape);
    expect_domain(domain, 1, 1);
    al_domain_free(domain, fill);
    al_domain_destroy(domain);

    domain = al_domain_create(1024);
    assert(domain);
    al_arena_init_in(&overflow, UINT32_MAX, 4);
    al_arena_t before = overflow;
    unsigned char input = 0x7b;
    al_handle_t h;
    assert(!al_arena_alloc_in(domain, &overflow, &input, UINT32_MAX, &h));
    expect_same_arena(&overflow, &before);
    assert(input == 0x7b);
    expect_domain(domain, 0, 0);
    al_arena_destroy_in(domain, &overflow);
    al_domain_destroy(domain);
}

int main(void)
{
    test_model();
    test_layouts();
    test_retirement();
    test_empty_and_overflow();
    for (unsigned second = 0; second < 2; ++second) {
        test_growth_failure(0, second != 0);
        test_growth_failure(8, second != 0);
        test_clone(12, 8, 16, true, second != 0);
        test_clone(31, 16, 32, false, second != 0);
        test_clone(1, 1, 4, false, second != 0);
    }
    return 0;
}
