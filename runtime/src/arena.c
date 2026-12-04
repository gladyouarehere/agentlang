#define _XOPEN_SOURCE 700
#include "agentlang_mem.h"

#include <string.h>

void al_arena_init_in(al_arena_t *a, uint32_t elem_size, uint32_t elem_align)
{
    uint32_t align = elem_align < 4 ? 4 : elem_align;
    uint64_t size = elem_size < 4 ? 4 : elem_size;
    uint64_t stride = (size + align - 1) & ~((uint64_t)align - 1);
    *a = (al_arena_t){ .free_head = AL_ARENA_NIL, .align = align,
                       .stride = stride <= UINT32_MAX ? (uint32_t)stride : 0 };
}

/* Build a replacement off to the side. cap and stride are u32 on LP64. */
static bool copy_storage(al_domain_t *d, const al_arena_t *src, al_arena_t *dst,
                         uint32_t cap, bool exact)
{
    if (!dst->stride) return false;
    if (!cap) return true;
    void *slots = al_domain_alloc(d, (size_t)cap * dst->stride, dst->align);
    if (!slots) return false;
    uint32_t *gens = al_domain_alloc(d, (size_t)cap * sizeof(*gens), _Alignof(uint32_t));
    if (!gens) {
        al_domain_free(d, slots);
        return false;
    }
    dst->slots = slots;
    dst->gens = gens;
    dst->cap = cap;
    /* Fresh domain pages are zero: reserve the spare capacity without touching it. */
    if (src->high) {
        memcpy(gens, src->gens, (size_t)src->high * sizeof(*gens));
        if (exact) {
            memcpy(slots, src->slots, (size_t)src->high * src->stride);
        } else {
            for (uint32_t i = src->free_head; i != AL_ARENA_NIL;) {
                uint32_t next;
                memcpy(&next, al_arena_slot(src, i), sizeof(next));
                memcpy(al_arena_slot(dst, i), &next, sizeof(next));
                i = next;
            }
        }
    }
    return true;
}

bool al_arena_alloc_in(al_domain_t *d, al_arena_t *a, const void *elem,
                       uint32_t elem_size, al_handle_t *out)
{
    void *old_slots = NULL;
    uint32_t i = a->free_head;
    if (i != AL_ARENA_NIL) {
        memcpy(&a->free_head, al_arena_slot(a, i), sizeof(a->free_head));
    } else {
        if (a->high == a->cap) {
            const uint32_t max = UINT32_MAX - 1;
            if (a->cap == max) return false;
            uint32_t cap = !a->cap ? 8 : a->cap > max / 2 ? max : a->cap * 2;
            al_arena_t grown = *a;
            if (!copy_storage(d, a, &grown, cap, true)) return false;
            /* elem may point into the old slot buffer. */
            old_slots = a->slots;
            al_domain_free(d, a->gens);
            *a = grown;
        }
        i = a->high++;
    }
    memcpy(al_arena_slot(a, i), elem, elem_size);
    if (old_slots) al_domain_free(d, old_slots);
    a->len++;
    *out = (al_handle_t){ .index = i, .gen = ++a->gens[i] };
    return true;
}

bool al_arena_free_in(al_arena_t *a, al_handle_t h)
{
    if (!al_arena_live(a, h)) return false;
    if (++a->gens[h.index] != UINT32_MAX - 1) {
        memcpy(al_arena_slot(a, h.index), &a->free_head, sizeof(a->free_head));
        a->free_head = h.index;
    }
    a->len--;
    return true;
}

void al_arena_destroy_in(al_domain_t *d, al_arena_t *a)
{
    al_domain_free(d, a->slots);
    al_domain_free(d, a->gens);
    *a = (al_arena_t){ .free_head = AL_ARENA_NIL, .stride = a->stride, .align = a->align };
}

bool al_arena_clone_in(al_domain_t *d, const al_arena_t *src, al_arena_t *dst)
{
    al_arena_t copy = *src;
    if (!copy_storage(d, src, &copy, src->cap, true)) return false;
    *dst = copy;
    return true;
}

bool al_arena_clone_shape_in(al_domain_t *d, const al_arena_t *src, al_arena_t *dst,
                             uint32_t elem_size, uint32_t elem_align)
{
    al_arena_t copy;
    al_arena_init_in(&copy, elem_size, elem_align);
    copy.high = src->high;
    copy.len = src->len;
    copy.free_head = src->free_head;
    if (!copy_storage(d, src, &copy, src->cap, false)) return false;
    *dst = copy;
    return true;
}
