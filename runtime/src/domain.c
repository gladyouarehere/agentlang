#define _XOPEN_SOURCE 700
#include "agentlang_mem.h"
#include <stdlib.h>
#include <string.h>

typedef struct al_block {
    struct al_block *next, **link;
    size_t size;
    unsigned char data[];
} al_block_t;

struct al_domain {
    al_block_t *head;
    size_t quota, bytes, count;
};

/* The padding stores the payload offset at both ends, keeping the header aligned. */
static al_block_t *block_of(unsigned char *ptr) {
    return (al_block_t *)(ptr - ptr[-1] - offsetof(al_block_t, data));
}

static void unlink_block(al_domain_t *domain, al_block_t *block) {
    *block->link = block->next;
    if (block->next) block->next->link = block->link;
    domain->bytes -= block->size;
    --domain->count;
}

static void free_blocks(al_block_t *block) {
    while (block) {
        al_block_t *next = block->next;
        free(block);
        block = next;
    }
}

al_domain_t *al_domain_create(size_t quota_bytes) {
    al_domain_t *domain = malloc(sizeof(*domain));
    if (domain) *domain = (al_domain_t){ .quota = quota_bytes ? quota_bytes : SIZE_MAX };
    return domain;
}

void al_domain_destroy(al_domain_t *domain) {
    free_blocks(domain->head);
    free(domain);
}

void *al_domain_alloc(al_domain_t *domain, size_t size, size_t align) {
    return al_domain_realloc(domain, NULL, size, align);
}

void *al_domain_realloc(al_domain_t *domain, void *ptr, size_t size, size_t align) {
    if (align == 0 || align > 64) return NULL;

    al_block_t *block = ptr ? block_of(ptr) : NULL;
    const size_t old_size = block ? block->size : 0;
    const size_t base_bytes = domain->bytes - old_size;
    if (size > domain->quota - base_bytes) return NULL;
    if (block && size == old_size && (uintptr_t)ptr % align == 0) return ptr;

    const size_t old_offset = block ? block->data[0] : 0;
    /* Even a shrinking realloc must keep the old prefix until it can be moved. */
    const size_t padding = old_offset > align ? old_offset : align;
    const size_t overhead = sizeof(*block) + padding + (size == 0);
    if (size > SIZE_MAX - overhead) return NULL;
    block = old_offset ? realloc(block, overhead + size) : malloc(overhead + size);
    if (!block) return NULL;

    const size_t rem = (uintptr_t)(block->data + 1) % align;
    const size_t offset = rem ? 1 + align - rem : 1;
    unsigned char *payload = block->data + offset;
    const size_t preserved = old_size < size ? old_size : size;
    if (preserved && offset != old_offset) memmove(payload, block->data + old_offset, preserved);
    if (size > preserved) memset(payload + preserved, 0, size - preserved);
    block->data[0] = payload[-1] = (unsigned char)offset;

    if (!old_offset) {
        block->next = domain->head;
        block->link = &domain->head;
        ++domain->count;
    }
    *block->link = block;
    if (block->next) block->next->link = &block->next;
    block->size = size;
    domain->bytes = base_bytes + size;
    return payload;
}

void al_domain_free(al_domain_t *domain, void *ptr) {
    if (!ptr) return;
    al_block_t *block = block_of(ptr);
    unlink_block(domain, block);
    free(block);
}

size_t al_domain_bytes(const al_domain_t *domain) {
    return domain->bytes;
}

size_t al_domain_count(const al_domain_t *domain) {
    return domain->count;
}

size_t al_domain_retain_only(al_domain_t *domain, void *const *keep, size_t n) {
    const size_t old_count = domain->count;
    al_block_t *removed = NULL;
    for (al_block_t *block = domain->head; block;) {
        al_block_t *next = block->next;
        const void *payload = block->data + block->data[0];
        size_t i = 0;
        while (i < n && keep[i] != payload) ++i;
        if (i == n) {
            unlink_block(domain, block);
            block->next = removed;
            removed = block;
        }
        block = next;
    }
    /* The keep array itself may live in the domain. */
    free_blocks(removed);
    return old_count - domain->count;
}
