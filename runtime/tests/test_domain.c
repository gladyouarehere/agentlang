#define _XOPEN_SOURCE 700
#include "agentlang_mem.h"
#include <assert.h>
#include <string.h>

static void usage(const al_domain_t *domain, size_t bytes, size_t count) {
    assert(al_domain_bytes(domain) == bytes);
    assert(al_domain_count(domain) == count);
}

static void filled(const unsigned char *block, size_t size, unsigned char byte) {
    for (size_t i = 0; i < size; ++i) assert(block[i] == byte);
}

static void alignments_and_destroy(void) {
    enum { ALIGNMENTS = 64, SMALL = 13, LARGE = 32 };
    al_domain_t *domain = al_domain_create(0);
    assert(domain);
    unsigned char *blocks[ALIGNMENTS];
    for (size_t i = 0; i < ALIGNMENTS; ++i) {
        const size_t align = i + 1;
        blocks[i] = al_domain_alloc(domain, SMALL, align);
        assert(blocks[i] && (uintptr_t)blocks[i] % align == 0);
        filled(blocks[i], SMALL, 0);
        memset(blocks[i], (int)align, SMALL);
    }
    usage(domain, ALIGNMENTS * SMALL, ALIGNMENTS);

    for (size_t i = 0; i < ALIGNMENTS; ++i) {
        const size_t align = ALIGNMENTS - i;
        blocks[i] = al_domain_realloc(domain, blocks[i], LARGE, align);
        assert(blocks[i] && (uintptr_t)blocks[i] % align == 0);
        filled(blocks[i], SMALL, (unsigned char)(i + 1));
        filled(blocks[i] + SMALL, LARGE - SMALL, 0);
        usage(domain, ALIGNMENTS * SMALL + (i + 1) * (LARGE - SMALL), ALIGNMENTS);
    }
    al_domain_destroy(domain);
}

static void quota_and_realloc(void) {
    al_domain_t *domain = al_domain_create(20);
    assert(domain);
    usage(domain, 0, 0);
    unsigned char *a = al_domain_realloc(domain, NULL, 8, 3);
    unsigned char *b = al_domain_alloc(domain, 5, 7);
    assert(a && b);
    memset(a, 0xab, 8);
    memset(b, 0xcd, 5);
    usage(domain, 13, 2);

    assert(!al_domain_alloc(domain, 8, 1));
    assert(!al_domain_realloc(domain, a, 16, 64));
    usage(domain, 13, 2);
    filled(a, 8, 0xab);
    filled(b, 5, 0xcd);

    a = al_domain_realloc(domain, a, 15, 64);
    assert(a && (uintptr_t)a % 64 == 0);
    usage(domain, 20, 2);
    filled(a, 8, 0xab);
    filled(a + 8, 7, 0);
    filled(b, 5, 0xcd);
    memset(a + 8, 0xab, 7);
    assert(!al_domain_alloc(domain, 1, 1));

    unsigned char *empty = al_domain_alloc(domain, 0, 17);
    assert(empty && (uintptr_t)empty % 17 == 0);
    usage(domain, 20, 3);
    al_domain_free(domain, empty);
    al_domain_free(domain, NULL);

    a = al_domain_realloc(domain, a, 3, 1);
    assert(a);
    usage(domain, 8, 2);
    filled(a, 3, 0xab);
    a = al_domain_realloc(domain, a, 15, 11);
    assert(a && (uintptr_t)a % 11 == 0);
    usage(domain, 20, 2);
    filled(a, 3, 0xab);
    filled(a + 3, 12, 0);
    filled(b, 5, 0xcd);
    al_domain_free(domain, b);
    usage(domain, 15, 1);
    al_domain_free(domain, a);
    usage(domain, 0, 0);
    al_domain_destroy(domain);
}

static void overflow(void) {
    al_domain_t *domain = al_domain_create(0);
    assert(domain);
    assert(!al_domain_alloc(domain, SIZE_MAX, 64));
    assert(!al_domain_alloc(domain, 1, 0));
    assert(!al_domain_alloc(domain, 1, 65));
    usage(domain, 0, 0);

    unsigned char *block = al_domain_alloc(domain, 4, 17);
    assert(block);
    memset(block, 0x5a, 4);
    assert(!al_domain_realloc(domain, block, SIZE_MAX - 1, 1));
    usage(domain, 4, 1);
    filled(block, 4, 0x5a);
    al_domain_free(domain, block);
    usage(domain, 0, 0);
    al_domain_destroy(domain);
}

static void retain_only(void) {
    al_domain_t *domain = al_domain_create(0);
    assert(domain);
    unsigned char *first = al_domain_alloc(domain, 5, 3);
    unsigned char *discard = al_domain_alloc(domain, 7, 17);
    unsigned char *last = al_domain_alloc(domain, 11, 64);
    enum { KEEP_SIZE = 6 };
    void **keep = al_domain_alloc(domain, KEEP_SIZE * sizeof(*keep), _Alignof(void *));
    assert(first && discard && last && keep);
    memset(first, 0x51, 5);
    memset(last, 0x61, 11);
    unsigned char foreign;
    keep[0] = last;
    keep[1] = first;
    keep[2] = last;
    keep[3] = discard + 1;
    keep[4] = &foreign;
    keep[5] = NULL;
    assert(al_domain_retain_only(domain, keep, KEEP_SIZE) == 2);
    usage(domain, 16, 2);
    filled(first, 5, 0x51);
    filled(last, 11, 0x61);
    assert(al_domain_retain_only(domain, NULL, 0) == 2);
    usage(domain, 0, 0);
    al_domain_destroy(domain);
}

int main(void) {
    alignments_and_destroy();
    quota_and_realloc();
    overflow();
    retain_only();
    return 0;
}
