/* SDL runs in the separate display process, never on a cell stack. */
#include "agentlang_resource.h"
#ifdef __linux__
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/un.h>
#include <sys/uio.h>
#ifndef SO_PEERCRED
#define SO_PEERCRED 17
#endif

#define AL_RESOURCE_WINDOW 0x57494e01u

static struct sockaddr_un window_address;
static socklen_t window_address_len;

__attribute__((constructor)) static void window_init_address(void)
{
    const char *path = getenv("AGENTLANG_WINDOW_SOCKET");
    const char *dir = getenv("XDG_RUNTIME_DIR");
    const char suffix[] = "/agentlang-window.sock";
    size_t n;
    window_address.sun_family = AF_UNIX;
    if (path && *path) {
        n = strlen(path);
        if (path[0] != '/' || n >= sizeof window_address.sun_path) return;
        memcpy(window_address.sun_path, path, n + 1);
    } else {
        if (!dir || dir[0] != '/') return;
        n = strlen(dir);
        if (n + sizeof suffix > sizeof window_address.sun_path) return;
        memcpy(window_address.sun_path, dir, n);
        memcpy(window_address.sun_path + n, suffix, sizeof suffix);
        n += sizeof suffix - 1;
    }
    window_address_len = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + n + 1);
}

AL_SERVICE static al_handle_t al_window_open(al_ctx_t *ctx, uint32_t width, uint32_t height)
{
    if (!window_address_len || !width || width > 8192 || !height || height > 8192)
        return (al_handle_t){0};
    long fd = syscall(SYS_socket, AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) return (al_handle_t){0};
    struct { pid_t pid; uid_t uid; gid_t gid; } peer;
    socklen_t peer_len = sizeof peer;
    uint32_t request[3] = {0, width, height};
    if (syscall(SYS_connect, fd, &window_address, window_address_len) < 0 ||
        syscall(SYS_getsockopt, fd, SOL_SOCKET, SO_PEERCRED, &peer, &peer_len) < 0 ||
        peer_len != sizeof peer || peer.uid != (uid_t)syscall(SYS_geteuid) ||
        syscall(SYS_sendto, fd, request, sizeof request, MSG_DONTWAIT | MSG_NOSIGNAL, NULL, 0) !=
            (long)sizeof request) {
        (void)syscall(SYS_close, fd);
        return (al_handle_t){0};
    }
    return al_resource_adopt(ctx, AL_RESOURCE_WINDOW, (int)fd);
}

AL_SERVICE static int64_t al_window_next(al_ctx_t *ctx, al_handle_t h)
{
    int fd = al_resource_fd(ctx, AL_RESOURCE_WINDOW, h);
    if (fd < 0) return -EBADF;
    uint32_t event[3];
    long n = syscall(SYS_recvfrom, fd, event, sizeof event, MSG_DONTWAIT | MSG_TRUNC, NULL, NULL);
    if (n < 0) return -(int64_t)errno;
    if (!n) return -EPIPE;
    if (n != (long)sizeof event || event[0] < 1 || event[0] > 5 ||
        event[1] > 0xffffffu || event[2] > 0xffffffu ||
        (event[0] != 3 && event[2] != 0) ||
        (event[0] == 3 && (!event[1] || !event[2])) ||
        (event[0] == 4 && event[1] != 0) || (event[0] == 5 && !event[1]))
        return -EPROTO;
    return (int64_t)(((uint64_t)event[0] << 48) | ((uint64_t)event[1] << 24) | event[2]);
}

AL_SERVICE static int64_t al_window_present(al_ctx_t *ctx, al_handle_t h, const al_bytes_t *pixels,
                                            uint32_t width, uint32_t height)
{
    int fd = al_resource_fd(ctx, AL_RESOURCE_WINDOW, h);
    if (fd < 0) return -EBADF;
    if (!width || width > 128 || !height || height > 128 || pixels->len != width * height * 4u)
        return -EINVAL;
    uint32_t header[3] = {6, width, height};
    struct iovec vectors[2] = {{header, sizeof header}, {pixels->data, pixels->len}};
    struct msghdr message = {.msg_iov = vectors, .msg_iovlen = 2};
    long n = syscall(SYS_sendmsg, fd, &message, MSG_DONTWAIT | MSG_NOSIGNAL);
    return n < 0 ? -(int64_t)errno : n == (long)(sizeof header + pixels->len) ? 0 : -EIO;
}

AL_SERVICE static int64_t al_window_watch(al_ctx_t *ctx, al_handle_t h, uint64_t id)
{
    return al_resources_poll_watch(ctx, AL_RESOURCE_WINDOW, h, id, POLLIN);
}

AL_SERVICE static bool al_window_close(al_ctx_t *ctx, al_handle_t h)
{
    return al_resource_close(ctx, AL_RESOURCE_WINDOW, h);
}
#else
AL_SERVICE static al_handle_t al_window_open(al_ctx_t *ctx, uint32_t width, uint32_t height)
{ (void)ctx; (void)width; (void)height; return (al_handle_t){0}; }
AL_SERVICE static int64_t al_window_next(al_ctx_t *ctx, al_handle_t h)
{ (void)ctx; (void)h; return -EBADF; }
AL_SERVICE static int64_t al_window_present(al_ctx_t *ctx, al_handle_t h, const al_bytes_t *pixels,
                                            uint32_t width, uint32_t height)
{ (void)ctx; (void)h; (void)pixels; (void)width; (void)height; return -EBADF; }
AL_SERVICE static int64_t al_window_watch(al_ctx_t *ctx, al_handle_t h, uint64_t id)
{ (void)ctx; (void)h; (void)id; return -EBADF; }
AL_SERVICE static bool al_window_close(al_ctx_t *ctx, al_handle_t h)
{ (void)ctx; (void)h; return false; }
#endif
