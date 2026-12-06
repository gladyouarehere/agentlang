#include "agentlang_host_base.h"

#ifdef __linux__
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>

AL_SERVICE static al_resource_slot_t *tcp_listener(al_ctx_t *ctx, al_handle_t h)
{
    if (al_resource_fd(ctx, AL_RESOURCE_TCP_LISTENER, h) < 0) return NULL;
    return &((al_ctx_host_t *)ctx->host)->resources->slots[h.index - AL_RESOURCE_INDEX_BASE];
}

AL_SERVICE static al_handle_t al_tcp_listen(al_ctx_t *ctx, uint16_t port)
{
    long fd = syscall(SYS_socket, AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) return (al_handle_t){0};
    struct sockaddr_in addr = {.sin_family = AF_INET, .sin_port = htons(port),
                               .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    if (syscall(SYS_bind, fd, &addr, sizeof addr) < 0 || syscall(SYS_listen, fd, 128) < 0) {
        (void)syscall(SYS_close, fd);
        return (al_handle_t){0};
    }
    return al_resource_adopt(ctx, AL_RESOURCE_TCP_LISTENER, (int)fd);
}

AL_SERVICE static int64_t al_tcp_port(al_ctx_t *ctx, al_handle_t h)
{
    int fd = al_resource_fd(ctx, AL_RESOURCE_TCP_LISTENER, h);
    if (fd < 0) return -EBADF;
    struct sockaddr_in addr = {0};
    socklen_t len = sizeof addr;
    if (syscall(SYS_getsockname, fd, &addr, &len) < 0) return -(int64_t)errno;
    return ntohs(addr.sin_port);
}

AL_SERVICE static al_handle_t al_tcp_accept(al_ctx_t *ctx, al_handle_t h)
{
    al_resource_slot_t *listener = tcp_listener(ctx, h);
    if (!listener) return (al_handle_t){0};
    long fd = syscall(SYS_accept4, listener->fd, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
    if (fd < 0) {
        listener->accept_error = -errno;
        return (al_handle_t){0};
    }
    al_handle_t stream = al_resource_adopt(ctx, AL_RESOURCE_TCP_STREAM, (int)fd);
    listener->accept_error = stream.gen ? 0 : -EMFILE;
    return stream;
}

AL_SERVICE static int64_t al_tcp_accept_error(al_ctx_t *ctx, al_handle_t h)
{
    al_resource_slot_t *listener = tcp_listener(ctx, h);
    return listener ? listener->accept_error : -EBADF;
}

AL_SERVICE static int64_t al_tcp_read(al_ctx_t *ctx, al_handle_t h, al_bytes_t *buf,
                                       uint64_t start, uint64_t count)
{
    int fd = al_resource_fd(ctx, AL_RESOURCE_TCP_STREAM, h);
    if (fd < 0) return -EBADF;
    if (!stream_range(buf, start, count)) return -EINVAL;
    if (!count) return 0;
    long n = syscall(SYS_recvfrom, fd, buf->data + start, (size_t)count, MSG_DONTWAIT, NULL, NULL);
    return n < 0 ? -(int64_t)errno : (int64_t)n;
}

AL_SERVICE static int64_t al_tcp_write(al_ctx_t *ctx, al_handle_t h, const al_bytes_t *buf,
                                        uint64_t start, uint64_t count)
{
    int fd = al_resource_fd(ctx, AL_RESOURCE_TCP_STREAM, h);
    if (fd < 0) return -EBADF;
    if (!stream_range(buf, start, count)) return -EINVAL;
    if (!count) return 0;
    long n = syscall(SYS_sendto, fd, buf->data + start, (size_t)count,
                     MSG_DONTWAIT | MSG_NOSIGNAL, NULL, 0);
    return n < 0 ? -(int64_t)errno : (int64_t)n;
}
#else
AL_SERVICE static al_handle_t al_tcp_listen(al_ctx_t *ctx, uint16_t port)
{ (void)ctx; (void)port; return (al_handle_t){0}; }
AL_SERVICE static int64_t al_tcp_port(al_ctx_t *ctx, al_handle_t h)
{ (void)ctx; (void)h; return -EBADF; }
AL_SERVICE static al_handle_t al_tcp_accept(al_ctx_t *ctx, al_handle_t h)
{ (void)ctx; (void)h; return (al_handle_t){0}; }
AL_SERVICE static int64_t al_tcp_accept_error(al_ctx_t *ctx, al_handle_t h)
{ (void)ctx; (void)h; return -EBADF; }
AL_SERVICE static int64_t al_tcp_read(al_ctx_t *ctx, al_handle_t h, al_bytes_t *buf,
                                       uint64_t start, uint64_t count)
{ (void)ctx; (void)h; (void)buf; (void)start; (void)count; return -EBADF; }
AL_SERVICE static int64_t al_tcp_write(al_ctx_t *ctx, al_handle_t h, const al_bytes_t *buf,
                                        uint64_t start, uint64_t count)
{ (void)ctx; (void)h; (void)buf; (void)start; (void)count; return -EBADF; }
#endif

AL_SERVICE static bool al_tcp_close_listener(al_ctx_t *ctx, al_handle_t h)
{
    return al_resource_close(ctx, AL_RESOURCE_TCP_LISTENER, h);
}

AL_SERVICE static bool al_tcp_close(al_ctx_t *ctx, al_handle_t h)
{
    return al_resource_close(ctx, AL_RESOURCE_TCP_STREAM, h);
}

AL_SERVICE static int64_t al_poll_watch_tcp_listener(al_ctx_t *ctx, al_handle_t h, uint64_t id)
{
    return al_resources_poll_watch(ctx, AL_RESOURCE_TCP_LISTENER, h, id, POLLIN);
}

AL_SERVICE static int64_t al_poll_watch_tcp_read(al_ctx_t *ctx, al_handle_t h, uint64_t id)
{
    return al_resources_poll_watch(ctx, AL_RESOURCE_TCP_STREAM, h, id, POLLIN);
}

AL_SERVICE static int64_t al_poll_watch_tcp_write(al_ctx_t *ctx, al_handle_t h, uint64_t id)
{
    return al_resources_poll_watch(ctx, AL_RESOURCE_TCP_STREAM, h, id, POLLOUT);
}
