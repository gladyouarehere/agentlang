#define _XOPEN_SOURCE 700
#include "event.h"
#include "agentlang_native.h"
#include "agentlang_resource.h"

#include <errno.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/eventfd.h>
#endif

AL_SERVICE al_handle_t al_event_open(al_ctx_t *ctx)
{
#ifdef __linux__
    long fd = syscall(SYS_eventfd2, 0, EFD_NONBLOCK | EFD_CLOEXEC);
    return al_resource_adopt(ctx, AL_RESOURCE_EVENT, (int)fd);
#else
    (void)ctx;
    return (al_handle_t){0};
#endif
}

AL_SERVICE int64_t al_event_add(al_ctx_t *ctx, al_handle_t h, uint64_t value)
{
    int fd = al_resource_fd(ctx, AL_RESOURCE_EVENT, h);
    if (fd < 0) return -EBADF;
    return AL_SYS_WRITE(fd, &value, sizeof value) < 0 ? -(int64_t)errno : 0;
}

AL_SERVICE int64_t al_event_take(al_ctx_t *ctx, al_handle_t h)
{
    int fd = al_resource_fd(ctx, AL_RESOURCE_EVENT, h);
    if (fd < 0) return -EBADF;
    uint64_t value;
    if (AL_SYS_READ(fd, &value, sizeof value) < 0) return -(int64_t)errno;
    return value > INT64_MAX ? INT64_MAX : (int64_t)value;
}

AL_SERVICE bool al_event_close(al_ctx_t *ctx, al_handle_t h)
{
    return al_resource_close(ctx, AL_RESOURCE_EVENT, h);
}
