#define _XOPEN_SOURCE 700
#define _DEFAULT_SOURCE
#include "agentlang_mem.h"
#include "agentlang_native.h"
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

/* Every block is its own anonymous private mapping, so the paths reachable
 * from cell code (alloc, realloc, free) call only mmap, munmap, memmove and
 * memset: no recursion, no indirect calls, and a stack bound that can be read
 * off the machine code. The header sits at the page-aligned start of the
 * mapping and the payload follows it at offset < AL_MAX_OFFSET < page size,
 * so rounding a payload pointer down to the page finds its header. */
typedef struct al_block {
    struct al_block *next, **link;
    size_t size;   /* live payload bytes */
    size_t cap;    /* mapping length, a multiple of the page size */
    size_t offset; /* payload offset from the mapping start */
    bool kept;     /* reset when releasing unkept blocks */
} al_block_t;

enum { AL_MAX_ALIGN = 64 };
#define AL_MAX_OFFSET (sizeof(al_block_t) + AL_MAX_ALIGN - 1)

struct al_domain {
    al_block_t *head;
    size_t quota, bytes, count, page;
};

static al_block_t *block_of(const al_domain_t *domain, const void *ptr) {
    const uintptr_t addr = (uintptr_t)ptr;
    return (al_block_t *)(addr - addr % domain->page);
}

/* Smallest payload offset past the header that is a multiple of align from a
 * page-aligned base; align may be any value in 1..64. */
static size_t payload_offset(const al_block_t *block, size_t align) {
    const size_t rem = ((uintptr_t)block + sizeof(al_block_t)) % align;
    return sizeof(al_block_t) + (rem ? align - rem : 0);
}

static void unlink_block(al_domain_t *domain, al_block_t *block) {
    *block->link = block->next;
    if (block->next) block->next->link = block->link;
    domain->bytes -= block->size;
    --domain->count;
}

static void unmap_blocks(al_block_t *block) {
    while (block) {
        al_block_t *next = block->next;
        AL_SYS_MUNMAP(block, block->cap);
        block = next;
    }
}

al_domain_t *al_domain_create(size_t quota_bytes) {
    const long page = sysconf(_SC_PAGESIZE);
    if (page <= 0 || (size_t)page < 2 * AL_MAX_OFFSET || ((size_t)page & ((size_t)page - 1)))
        return NULL;
    al_domain_t *domain = malloc(sizeof(*domain));
    if (domain)
        *domain = (al_domain_t){ .quota = quota_bytes ? quota_bytes : SIZE_MAX,
                                 .page = (size_t)page };
    return domain;
}

void al_domain_destroy(al_domain_t *domain) {
    unmap_blocks(domain->head);
    free(domain);
}

void *al_domain_alloc(al_domain_t *domain, size_t size, size_t align) {
    return al_domain_realloc(domain, NULL, size, align);
}

void *al_domain_realloc(al_domain_t *domain, void *ptr, size_t size, size_t align) {
    if (align == 0 || align > AL_MAX_ALIGN) return NULL;

    al_block_t *block = ptr ? block_of(domain, ptr) : NULL;
    const size_t old_size = block ? block->size : 0;
    const size_t base_bytes = domain->bytes - old_size;
    if (size > domain->quota - base_bytes) return NULL;
    const size_t preserved = old_size < size ? old_size : size;

    if (block) {
        const size_t offset = payload_offset(block, align);
        if (offset <= block->cap && size <= block->cap - offset) {
            unsigned char *base = (unsigned char *)block;
            if (preserved && offset != block->offset)
                memmove(base + offset, base + block->offset, preserved);
            /* Bytes past the old size may be stale after an earlier shrink. */
            if (size > preserved) memset(base + offset + preserved, 0, size - preserved);
            block->offset = offset;
            block->size = size;
            domain->bytes = base_bytes + size;
            return base + offset;
        }
    }

    /* Room for the header, the worst-case alignment padding and the payload. */
    const size_t page = domain->page;
    if (size > SIZE_MAX - AL_MAX_OFFSET - page) return NULL;
    const size_t need = AL_MAX_OFFSET + size;
    const size_t len = need + (page - need % page) % page;
    void *map = AL_SYS_MMAP(NULL, len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (map == MAP_FAILED) return NULL;

    al_block_t *fresh = map;
    fresh->cap = len;
    fresh->offset = payload_offset(fresh, align);
    fresh->size = size;
    unsigned char *payload = (unsigned char *)map + fresh->offset;
    /* A fresh mapping is already zero beyond the preserved prefix. */
    if (preserved) memcpy(payload, (unsigned char *)block + block->offset, preserved);

    if (block) {
        fresh->next = block->next;
        fresh->link = block->link;
        AL_SYS_MUNMAP(block, block->cap);
    } else {
        fresh->next = domain->head;
        fresh->link = &domain->head;
        ++domain->count;
    }
    *fresh->link = fresh;
    if (fresh->next) fresh->next->link = &fresh->next;
    domain->bytes = base_bytes + size;
    return payload;
}

void al_domain_free(al_domain_t *domain, void *ptr) {
    if (!ptr) return;
    al_block_t *block = block_of(domain, ptr);
    unlink_block(domain, block);
    AL_SYS_MUNMAP(block, block->cap);
}

size_t al_domain_quota(const al_domain_t *domain) {
    return domain->quota;
}

bool al_domain_set_quota(al_domain_t *domain, size_t quota_bytes) {
    size_t quota = quota_bytes ? quota_bytes : SIZE_MAX;
    if (domain->bytes > quota) return false;
    domain->quota = quota;
    return true;
}

size_t al_domain_bytes(const al_domain_t *domain) {
    return domain->bytes;
}

size_t al_domain_count(const al_domain_t *domain) {
    return domain->count;
}

void al_domain_keep_block(al_domain_t *domain, const void *ptr, bool check_owner) {
    if (!ptr) return;
    if (!check_owner) {
        block_of(domain, ptr)->kept = true;
        return;
    }
    /* A signal may leave foreign pointers in state. Only touch known headers. */
    for (al_block_t *block = domain->head; block; block = block->next) {
        if ((unsigned char *)block + block->offset == ptr) {
            block->kept = true;
            return;
        }
    }
}

size_t al_domain_release_unkept(al_domain_t *domain) {
    const size_t old_count = domain->count;
    for (al_block_t *block = domain->head; block;) {
        al_block_t *next = block->next;
        if (block->kept) {
            block->kept = false;
        } else {
            unlink_block(domain, block);
            AL_SYS_MUNMAP(block, block->cap);
        }
        block = next;
    }
    return old_count - domain->count;
}
