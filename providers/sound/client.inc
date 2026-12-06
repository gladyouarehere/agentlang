/* The audio library runs in a separate process, never on a cell stack. */
#include "agentlang_resource.h"
#ifdef __linux__
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/un.h>
#ifndef SO_PEERCRED
#define SO_PEERCRED 17
#endif

#define AL_RESOURCE_SOUND 0x534e4401u
#define AL_SOUND_PACKET_MAX 4096u

static struct sockaddr_un sound_address;
static socklen_t sound_address_len;

/* The launcher chooses the endpoint before any cell or worker thread starts. */
__attribute__((constructor)) static void sound_init_address(void)
{
    const char *path = getenv("AGENTLANG_SOUND_SOCKET");
    const char *dir = getenv("XDG_RUNTIME_DIR");
    const char suffix[] = "/agentlang-sound.sock";
    size_t n;
    sound_address.sun_family = AF_UNIX;
    if (path && *path) {
        n = strlen(path);
        if (path[0] != '/' || n >= sizeof sound_address.sun_path) return;
        memcpy(sound_address.sun_path, path, n + 1);
    } else {
        if (!dir || dir[0] != '/') return;
        n = strlen(dir);
        if (n + sizeof suffix > sizeof sound_address.sun_path) return;
        memcpy(sound_address.sun_path, dir, n);
        memcpy(sound_address.sun_path + n, suffix, sizeof suffix);
        n += sizeof suffix - 1;
    }
    sound_address_len = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + n + 1);
}

AL_SERVICE static al_handle_t al_sound_open(al_ctx_t *ctx)
{
    if (!sound_address_len) return (al_handle_t){0};
    long fd = syscall(SYS_socket, AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) return (al_handle_t){0};
    const int send_buffer = 8192;
    struct { pid_t pid; uid_t uid; gid_t gid; } peer;
    socklen_t peer_len = sizeof peer;
    if (syscall(SYS_setsockopt, fd, SOL_SOCKET, SO_SNDBUF, &send_buffer, sizeof send_buffer) < 0 ||
        syscall(SYS_connect, fd, &sound_address, sound_address_len) < 0 ||
        syscall(SYS_getsockopt, fd, SOL_SOCKET, SO_PEERCRED, &peer, &peer_len) < 0 ||
        peer_len != sizeof peer || peer.uid != (uid_t)syscall(SYS_geteuid)) {
        (void)syscall(SYS_close, fd);
        return (al_handle_t){0};
    }
    return al_resource_adopt(ctx, AL_RESOURCE_SOUND, (int)fd);
}

AL_SERVICE static int64_t al_sound_write(al_ctx_t *ctx, al_handle_t h, const al_bytes_t *pcm,
                                         uint64_t start, uint64_t count)
{
    int fd = al_resource_fd(ctx, AL_RESOURCE_SOUND, h);
    if (fd < 0) return -EBADF;
    if (start > pcm->len || count > pcm->len - start || count > AL_SOUND_PACKET_MAX || count % 4)
        return -EINVAL;
    if (!count) return 0;
    long n = syscall(SYS_sendto, fd, pcm->data + start, (size_t)count,
                     MSG_DONTWAIT | MSG_NOSIGNAL, NULL, 0);
    return n < 0 ? -(int64_t)errno : (int64_t)n;
}

AL_SERVICE static bool al_sound_close(al_ctx_t *ctx, al_handle_t h)
{
    return al_resource_close(ctx, AL_RESOURCE_SOUND, h);
}
#else
AL_SERVICE static al_handle_t al_sound_open(al_ctx_t *ctx) { (void)ctx; return (al_handle_t){0}; }
AL_SERVICE static int64_t al_sound_write(al_ctx_t *ctx, al_handle_t h, const al_bytes_t *pcm,
                                         uint64_t start, uint64_t count)
{
    (void)ctx; (void)h; (void)pcm; (void)start; (void)count; return -EBADF;
}
AL_SERVICE static bool al_sound_close(al_ctx_t *ctx, al_handle_t h) { (void)ctx; (void)h; return false; }
#endif
