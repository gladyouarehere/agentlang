#ifndef AGENTLANG_MEM_H
#define AGENTLANG_MEM_H

#include "agentlang_rt.h"

/* A domain is used by one thread at a time. Quotas count live payload bytes;
 * zero quota is unlimited. Free/realloc accept NULL or a block of this domain. */
typedef struct al_domain al_domain_t;

al_domain_t *al_domain_create(size_t quota_bytes);
void al_domain_destroy(al_domain_t *domain);
void *al_domain_alloc(al_domain_t *domain, size_t size, size_t align);
void *al_domain_realloc(al_domain_t *domain, void *ptr, size_t size, size_t align);
void al_domain_free(al_domain_t *domain, void *ptr);
size_t al_domain_quota(const al_domain_t *domain); /* SIZE_MAX for unlimited */
/* Set the quota (0: unlimited), or leave it unchanged if live bytes exceed it. */
bool al_domain_set_quota(al_domain_t *domain, size_t quota_bytes);
size_t al_domain_bytes(const al_domain_t *domain);
size_t al_domain_count(const al_domain_t *domain);
/* Between invocations, keep the state blocks before releasing the rest.
 * Without check_owner, ptr must be NULL or a payload of this domain. */
void al_domain_keep_block(al_domain_t *domain, const void *ptr, bool check_owner);
size_t al_domain_release_unkept(al_domain_t *domain);

/* Element sizes and natural alignments are supplied by the verified layout.
 * Growth stages both new buffers before releasing either old buffer. */
void al_arena_init_in(al_arena_t *arena, uint32_t elem_size, uint32_t elem_align);
bool al_arena_alloc_in(al_domain_t *domain, al_arena_t *arena, const void *elem,
                       uint32_t elem_size, al_handle_t *out);
bool al_arena_free_in(al_arena_t *arena, al_handle_t handle);
void al_arena_destroy_in(al_domain_t *domain, al_arena_t *arena);
/* dst owns no buffers on entry and is unchanged on failure. */
bool al_arena_clone_in(al_domain_t *dst_domain, const al_arena_t *src, al_arena_t *dst);
bool al_arena_clone_shape_in(al_domain_t *dst_domain, const al_arena_t *src, al_arena_t *dst,
                             uint32_t elem_size, uint32_t elem_align);

/* A62 byte buffers. Growth reallocates within the domain; a failed growth leaves the
 * buffer and its contents unchanged. Capacity grows 0, 16, 32, ... and saturates
 * at AL_BYTES_MAX; growth fails when len is already AL_BYTES_MAX. */
bool al_bytes_grow_in(al_domain_t *domain, al_bytes_t *bytes);
/* Allocate exactly cap bytes for an empty buffer (cap 0 allocates nothing). */
bool al_bytes_reserve_exact_in(al_domain_t *domain, al_bytes_t *bytes, uint32_t cap);
void al_bytes_destroy_in(al_domain_t *domain, al_bytes_t *bytes);
/* dst owns no buffer on entry and is unchanged on failure. The copy's capacity is len. */
bool al_bytes_clone_in(al_domain_t *dst_domain, const al_bytes_t *src, al_bytes_t *dst);

/* Same growth schedule as Bytes; size is the stride of the verified element layout.
 * Append returns an uninitialized slot, or NULL without changing the sequence.
 * Remove moves into distinct storage and fails without changes for an invalid index. */
void *al_seq_append_in(al_domain_t *domain, al_seq_t *seq, size_t size);
bool al_seq_remove_in(al_seq_t *seq, size_t index, size_t size, void *out);

#endif
