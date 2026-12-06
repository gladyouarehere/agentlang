#ifndef AGENTLANG_RESOURCE_H
#define AGENTLANG_RESOURCE_H

#include "agentlang_rt.h"

/* Private host/provider contract. A provider owns a capability and one nonzero
 * kind per nominal handle type. The fd never crosses the import boundary. */
enum { AL_RESOURCE_EVENT = 1, AL_RESOURCE_LIMIT = 256 };
#define AL_RESOURCE_INDEX_BASE UINT32_C(0x80000000)

typedef struct {
    unsigned kind; /* zero is free; generation survives release */
    uint32_t gen;
    int fd;
    bool born, closing;
} al_resource_slot_t;

typedef struct al_resources {
    al_resource_slot_t slots[AL_RESOURCE_LIMIT];
    unsigned high;
    bool trial;
} al_resources_t;

/* Transfers fd even if no slot is available. The zero handle denotes failure.
 * Lookup borrows the fd until close; providers may not cache or export it. */
al_handle_t al_resource_adopt(al_ctx_t *ctx, unsigned kind, int fd);
int al_resource_fd(al_ctx_t *ctx, unsigned kind, al_handle_t h);
bool al_resource_close(al_ctx_t *ctx, unsigned kind, al_handle_t h);

/* One serialized probation or exec at a time. Finish at its publication decision. */
void al_resources_finish(al_resources_t *table, bool commit);
void al_resources_destroy(al_resources_t *table);

static inline bool al_resource_token(al_handle_t h)
{
    return h.index - AL_RESOURCE_INDEX_BASE < AL_RESOURCE_LIMIT && h.gen && !(h.gen & 1u);
}

#endif
