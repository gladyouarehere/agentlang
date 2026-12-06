#define _XOPEN_SOURCE 700
#include "agentlang_mem.h"

#include <string.h>

/* The capacity schedule of DESIGN.md A62: 16, then doubling, saturating at the u32 limit. */
static uint32_t next_cap(uint32_t cap)
{
    if (!cap) return 16;
    return cap > AL_BYTES_MAX / 2 ? AL_BYTES_MAX : cap * 2;
}

bool al_bytes_grow_in(al_domain_t *d, al_bytes_t *b)
{
    if (b->len < b->cap) return true;
    if (b->len == AL_BYTES_MAX) return false;
    uint32_t cap = next_cap(b->cap);
    /* A failed reallocation leaves the old block and its quota charge unchanged. */
    uint8_t *data = al_domain_realloc(d, b->data, cap, 1);
    if (!data) return false;
    b->data = data;
    b->cap = cap;
    return true;
}

bool al_bytes_reserve_exact_in(al_domain_t *d, al_bytes_t *b, uint32_t cap)
{
    *b = (al_bytes_t){0};
    if (!cap) return true;
    uint8_t *data = al_domain_alloc(d, cap, 1);
    if (!data) return false;
    b->data = data;
    b->cap = cap;
    return true;
}

void al_bytes_destroy_in(al_domain_t *d, al_bytes_t *b)
{
    al_domain_free(d, b->data);
    *b = (al_bytes_t){0};
}

bool al_bytes_clone_in(al_domain_t *d, const al_bytes_t *src, al_bytes_t *dst)
{
    al_bytes_t copy;
    if (!al_bytes_reserve_exact_in(d, &copy, src->len)) return false;
    if (src->len) memcpy(copy.data, src->data, src->len);
    copy.len = src->len;
    *dst = copy;
    return true;
}

void *al_seq_append_in(al_domain_t *d, al_seq_t *s, size_t size)
{
    if (s->len == s->cap) {
        if (s->len == UINT32_MAX) return NULL;
        uint32_t cap = next_cap(s->cap);
        if (size > SIZE_MAX / cap) return NULL;
        /* Any natural alignment divides the stride, up to the domain's maximum. */
        size_t align = size & (0 - size);
        uint8_t *data = al_domain_realloc(d, s->data, cap * size, align < 64 ? align : 64);
        if (!data) return NULL;
        s->data = data;
        s->cap = cap;
    }
    return s->data + s->len++ * size;
}

bool al_seq_remove_in(al_seq_t *s, size_t i, size_t size, void *out)
{
    if (i >= s->len) return false;
    uint8_t *slot = s->data + i * size;
    memcpy(out, slot, size);
    if (i + 1 < s->len) memmove(slot, slot + size, (s->len - i - 1) * size);
    --s->len;
    return true;
}
