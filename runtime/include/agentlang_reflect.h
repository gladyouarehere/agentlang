#ifndef AGENTLANG_REFLECT_H
#define AGENTLANG_REFLECT_H

#include "agentlang_json.h"
#include "agentlang_mem.h"

/* Input type tables describe verified native layouts. Pointers/buffers must be
 * readable; post-signal structural validation cannot prove native addresses safe. */
typedef struct al_reflect_options {
    size_t offset, limit, depth;
    bool unpaged;
} al_reflect_options_t;
#define AL_REFLECT_DEFAULTS ((al_reflect_options_t){.limit = 64, .depth = SIZE_MAX})
#define AL_REFLECT_UNPAGED ((al_reflect_options_t){.depth = SIZE_MAX, .unpaged = true})

typedef struct al_reflect_page {
    bool truncated, has_total;
    size_t total;
} al_reflect_page_t;

bool al_reflect_write(const al_type_desc_t *types, uint32_t type, const void *ptr,
                      const al_reflect_options_t *opts, al_json_t *json, al_reflect_page_t *page);

/* segment borrows bytes from path; fields borrows the valid choices from the
 * descriptor for an unknown field. bound is the length for index errors. */
typedef struct al_path_error {
    const char *code, *reason, *segment;
    size_t segment_len, bound;
    const al_field_desc_t *fields;
    uint32_t field_count;
} al_path_error_t;
bool al_reflect_resolve(const al_type_desc_t *types, uint32_t type_count, uint32_t root_type,
                        const void *root, const char *path, uint32_t *type_out,
                        const void **ptr_out, al_path_error_t *error);

typedef bool (*al_arena_visitor)(const al_arena_t *arena, uint32_t elem, void *user);
bool al_reflect_walk_arenas(const al_type_desc_t *types, uint32_t type, const void *ptr,
                            al_arena_visitor visit, void *user);
/* Visit owned buffers, using the bytes visitor for both Bytes and Seq storage.
 * For Seq, its len/cap count elements, not bytes. A NULL visitor skips that kind. */
typedef bool (*al_bytes_visitor)(const al_bytes_t *bytes, void *user);
bool al_reflect_walk_owned(const al_type_desc_t *types, uint32_t type, const void *ptr,
                           al_arena_visitor arena, al_bytes_visitor bytes, void *user);
/* On failure discard dst and its candidate domain. src is never modified. */
bool al_reflect_clone(const al_type_desc_t *types, uint32_t type, const void *src,
                      void *dst, al_domain_t *dst_domain);
bool al_reflect_validate(const al_type_desc_t *types, uint32_t type, const void *ptr,
                         const char **reason);

/* Load-time structural check of a descriptor's type table: known kinds, valid
 * buffer, payload-enum and sequence layouts, and acyclic graphs for the latter two.
 * Returns NULL, or the problem with the offending type index in *index_out. */
const char *al_reflect_types_problem(const al_type_desc_t *types, uint32_t type_count,
                                     uint32_t *index_out);

#endif
