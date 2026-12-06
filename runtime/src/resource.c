#define _XOPEN_SOURCE 700
#include "agentlang_resource.h"
#include "agentlang_host_base.h"
#include "agentlang_native.h"

#include <unistd.h>

AL_SERVICE static void drop_fd(int fd)
{
#ifdef __linux__
    (void)syscall(SYS_close, fd);
#else
    (void)close(fd);
#endif
}

AL_SERVICE static void release(al_resource_slot_t *s)
{
    drop_fd(s->fd);
    *s = (al_resource_slot_t){.gen = s->gen};
}

AL_SERVICE al_handle_t al_resource_adopt(al_ctx_t *ctx, unsigned kind, int fd)
{
    if (fd < 0) return (al_handle_t){0};
    al_resources_t *t = ((al_ctx_host_t *)ctx->host)->resources;
    for (unsigned i = 0; i < AL_RESOURCE_LIMIT; i++) {
        al_resource_slot_t *s = &t->slots[i];
        if (s->kind || s->gen == UINT32_MAX - 1) continue;
        *s = (al_resource_slot_t){.kind = kind, .gen = s->gen + 2, .fd = fd, .born = t->trial};
        if (i == t->high) t->high++;
        return (al_handle_t){AL_RESOURCE_INDEX_BASE + i, s->gen};
    }
    drop_fd(fd);
    return (al_handle_t){0};
}

AL_SERVICE static al_resource_slot_t *lookup(al_resources_t *t, unsigned kind, al_handle_t h)
{
    unsigned i = h.index - AL_RESOURCE_INDEX_BASE;
    if (i >= t->high) return NULL;
    al_resource_slot_t *s = &t->slots[i];
    return s->kind == kind && s->gen == h.gen && !s->closing ? s : NULL;
}

AL_SERVICE int al_resource_fd(al_ctx_t *ctx, unsigned kind, al_handle_t h)
{
    al_resource_slot_t *s = lookup(((al_ctx_host_t *)ctx->host)->resources, kind, h);
    return s ? s->fd : -1;
}

AL_SERVICE bool al_resource_close(al_ctx_t *ctx, unsigned kind, al_handle_t h)
{
    al_resources_t *t = ((al_ctx_host_t *)ctx->host)->resources;
    al_resource_slot_t *s = lookup(t, kind, h);
    if (!s) return false;
    if (t->trial && !s->born) s->closing = true;
    else release(s);
    return true;
}

void al_resources_finish(al_resources_t *t, bool commit)
{
    for (unsigned i = 0; i < t->high; i++) {
        al_resource_slot_t *s = &t->slots[i];
        if (commit ? s->closing : s->born) release(s);
        else s->closing = s->born = false;
    }
    t->trial = false;
}

void al_resources_destroy(al_resources_t *t)
{
    for (unsigned i = 0; i < t->high; i++)
        if (t->slots[i].kind) release(&t->slots[i]);
}
