#include "agentlang_host_base.h"

#ifdef __linux__
#include <fcntl.h>
#include <sys/stat.h>

/* Pin the operator-selected directory before any cell or worker starts. */
static int files_root_fd = -1;

__attribute__((constructor)) static void files_init_root(void)
{
    const char *path = getenv("AGENTLANG_FILES_ROOT");
    if (path && path[0] == '/')
        files_root_fd = open(path, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
}

AL_SERVICE static al_resource_slot_t *files_dir(al_ctx_t *ctx, al_handle_t h)
{
    if (al_resource_fd(ctx, AL_RESOURCE_FILE_DIR, h) < 0) return NULL;
    return &((al_ctx_host_t *)ctx->host)->resources->slots[h.index - AL_RESOURCE_INDEX_BASE];
}

/* Only a single component is accepted; directory handles provide traversal. */
AL_SERVICE static int files_name(const al_bytes_t *name, char out[256])
{
    if (!name->len || name->len > 255) return -EINVAL;
    if (name->data[0] == '.' && (name->len == 1 ||
        (name->len == 2 && name->data[1] == '.'))) return -EINVAL;
    for (uint32_t i = 0; i < name->len; i++) {
        if (!name->data[i] || name->data[i] == '/') return -EINVAL;
        out[i] = (char)name->data[i];
    }
    out[name->len] = '\0';
    return 0;
}

AL_SERVICE static al_handle_t al_files_root(al_ctx_t *ctx)
{
    if (files_root_fd < 0) return (al_handle_t){0};
    long fd = syscall(SYS_openat, files_root_fd, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC, 0);
    return al_resource_adopt(ctx, AL_RESOURCE_FILE_DIR, (int)fd);
}

AL_SERVICE static al_handle_t al_files_dir_open(al_ctx_t *ctx, al_handle_t h, const al_bytes_t *name)
{
    al_resource_slot_t *dir = files_dir(ctx, h);
    if (!dir) return (al_handle_t){0};
    char *component = ((al_ctx_host_t *)ctx->host)->resources->file_names[0];
    int error = files_name(name, component);
    if (error) {
        dir->accept_error = error;
        return (al_handle_t){0};
    }
    long fd = syscall(SYS_openat, dir->fd, component,
                      O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC, 0);
    if (fd < 0) {
        dir->accept_error = -errno;
        return (al_handle_t){0};
    }
    al_handle_t result = al_resource_adopt(ctx, AL_RESOURCE_FILE_DIR, (int)fd);
    dir->accept_error = result.gen ? 0 : -EMFILE;
    return result;
}

AL_SERVICE static al_handle_t al_files_open(al_ctx_t *ctx, al_handle_t h,
                                             const al_bytes_t *name, uint32_t mode)
{
    al_resource_slot_t *dir = files_dir(ctx, h);
    if (!dir) return (al_handle_t){0};
    char *component = ((al_ctx_host_t *)ctx->host)->resources->file_names[0];
    int error = files_name(name, component);
    if (!error && (!(mode & 3u) || (mode & ~31u) || ((mode & 4u) && !(mode & 2u)) ||
                   ((mode & 8u) && !(mode & 4u)) || ((mode & 16u) && !(mode & 2u))))
        error = -EINVAL;
    if (error) {
        dir->accept_error = error;
        return (al_handle_t){0};
    }
    int flags = (mode & 3u) == 3u ? O_RDWR : (mode & 2u) ? O_WRONLY : O_RDONLY;
    flags |= O_NOFOLLOW | O_NONBLOCK | O_NOCTTY | O_CLOEXEC;
    if (mode & 4u) flags |= O_CREAT;
    if (mode & 8u) flags |= O_EXCL;
    long fd = syscall(SYS_openat, dir->fd, component, flags, 0600);
    if (fd < 0) {
        dir->accept_error = -errno;
        return (al_handle_t){0};
    }
    struct stat *st = &((al_ctx_host_t *)ctx->host)->resources->file_stat;
    if (syscall(SYS_fstat, fd, st) < 0) error = -errno;
    else if (!S_ISREG(st->st_mode)) error = -EINVAL;
    else if ((mode & 16u) && syscall(SYS_ftruncate, fd, 0) < 0) error = -errno;
    if (error) {
        (void)syscall(SYS_close, fd);
        dir->accept_error = error;
        return (al_handle_t){0};
    }
    al_handle_t result = al_resource_adopt(ctx, AL_RESOURCE_FILE, (int)fd);
    dir->accept_error = result.gen ? 0 : -EMFILE;
    return result;
}

AL_SERVICE static int64_t al_files_open_error(al_ctx_t *ctx, al_handle_t h)
{
    al_resource_slot_t *dir = files_dir(ctx, h);
    return dir ? dir->accept_error : -EBADF;
}

AL_SERVICE static int64_t al_files_next(al_ctx_t *ctx, al_handle_t h,
                                        al_bytes_t *buf, uint64_t start)
{
    int fd = al_resource_fd(ctx, AL_RESOURCE_FILE_DIR, h);
    if (fd < 0) return -EBADF;
    if (!stream_range(buf, start, 255)) return -EINVAL;
    unsigned char *entry = ((al_ctx_host_t *)ctx->host)->resources->file_entry;
    long n = syscall(SYS_getdents64, fd, entry, 280);
    if (n < 0) return -(int64_t)errno;
    if (!n) return 0;
    uint16_t reclen;
    int64_t next;
    if (n < 20) return -EIO;
    memcpy(&next, entry + 8, sizeof next);
    memcpy(&reclen, entry + 16, sizeof reclen);
    if (reclen < 20 || reclen > (unsigned long)n) return -EIO;
    size_t len = 0;
    while (19 + len < reclen && entry[19 + len]) len++;
    if (!len || len > 255 || 19 + len == reclen) return -EIO;
    if (syscall(SYS_lseek, fd, next, SEEK_SET) < 0) return -(int64_t)errno;
    memcpy(buf->data + start, entry + 19, len);
    return (int64_t)len;
}

AL_SERVICE static int64_t al_files_read(al_ctx_t *ctx, al_handle_t h, al_bytes_t *buf,
                                        uint64_t start, uint64_t count)
{
    int fd = al_resource_fd(ctx, AL_RESOURCE_FILE, h);
    if (fd < 0) return -EBADF;
    if (!stream_range(buf, start, count)) return -EINVAL;
    if (!count) return 0;
    if (count > 4096) count = 4096;
    long n = AL_SYS_READ(fd, buf->data + start, (size_t)count);
    return n < 0 ? -(int64_t)errno : (int64_t)n;
}

AL_SERVICE static int64_t al_files_write(al_ctx_t *ctx, al_handle_t h, const al_bytes_t *buf,
                                         uint64_t start, uint64_t count)
{
    int fd = al_resource_fd(ctx, AL_RESOURCE_FILE, h);
    if (fd < 0) return -EBADF;
    if (!stream_range(buf, start, count)) return -EINVAL;
    if (!count) return 0;
    if (count > 4096) count = 4096;
    long n = AL_SYS_WRITE(fd, buf->data + start, (size_t)count);
    return n < 0 ? -(int64_t)errno : (int64_t)n;
}

AL_SERVICE static int64_t al_files_rename(al_ctx_t *ctx, al_handle_t from, const al_bytes_t *old_name,
                                          al_handle_t to, const al_bytes_t *new_name)
{
    int old_fd = al_resource_fd(ctx, AL_RESOURCE_FILE_DIR, from);
    int new_fd = al_resource_fd(ctx, AL_RESOURCE_FILE_DIR, to);
    if (old_fd < 0 || new_fd < 0) return -EBADF;
    al_resources_t *resources = ((al_ctx_host_t *)ctx->host)->resources;
    char *old_component = resources->file_names[0], *new_component = resources->file_names[1];
    if (files_name(old_name, old_component) || files_name(new_name, new_component)) return -EINVAL;
    /* RENAME_NOREPLACE is required: silently replacing a file loses data. */
    long result = syscall(SYS_renameat2, old_fd, old_component, new_fd, new_component, 1u);
    return result < 0 ? -(int64_t)errno : 0;
}

AL_SERVICE static int64_t al_files_unlink(al_ctx_t *ctx, al_handle_t h, const al_bytes_t *name)
{
    int fd = al_resource_fd(ctx, AL_RESOURCE_FILE_DIR, h);
    if (fd < 0) return -EBADF;
    char *component = ((al_ctx_host_t *)ctx->host)->resources->file_names[0];
    if (files_name(name, component)) return -EINVAL;
    long result = syscall(SYS_unlinkat, fd, component, 0);
    return result < 0 ? -(int64_t)errno : 0;
}
#else
AL_SERVICE static al_handle_t al_files_root(al_ctx_t *ctx)
{ (void)ctx; return (al_handle_t){0}; }
AL_SERVICE static al_handle_t al_files_dir_open(al_ctx_t *ctx, al_handle_t h, const al_bytes_t *name)
{ (void)ctx; (void)h; (void)name; return (al_handle_t){0}; }
AL_SERVICE static al_handle_t al_files_open(al_ctx_t *ctx, al_handle_t h, const al_bytes_t *name, uint32_t mode)
{ (void)ctx; (void)h; (void)name; (void)mode; return (al_handle_t){0}; }
AL_SERVICE static int64_t al_files_open_error(al_ctx_t *ctx, al_handle_t h)
{ (void)ctx; (void)h; return -EBADF; }
AL_SERVICE static int64_t al_files_next(al_ctx_t *ctx, al_handle_t h, al_bytes_t *buf, uint64_t start)
{ (void)ctx; (void)h; (void)buf; (void)start; return -EBADF; }
AL_SERVICE static int64_t al_files_read(al_ctx_t *ctx, al_handle_t h, al_bytes_t *buf, uint64_t start, uint64_t count)
{ (void)ctx; (void)h; (void)buf; (void)start; (void)count; return -EBADF; }
AL_SERVICE static int64_t al_files_write(al_ctx_t *ctx, al_handle_t h, const al_bytes_t *buf, uint64_t start, uint64_t count)
{ (void)ctx; (void)h; (void)buf; (void)start; (void)count; return -EBADF; }
AL_SERVICE static int64_t al_files_rename(al_ctx_t *ctx, al_handle_t from, const al_bytes_t *old_name,
                                          al_handle_t to, const al_bytes_t *new_name)
{ (void)ctx; (void)from; (void)old_name; (void)to; (void)new_name; return -EBADF; }
AL_SERVICE static int64_t al_files_unlink(al_ctx_t *ctx, al_handle_t h, const al_bytes_t *name)
{ (void)ctx; (void)h; (void)name; return -EBADF; }
#endif

AL_SERVICE static bool al_files_close(al_ctx_t *ctx, al_handle_t h)
{
    return al_resource_close(ctx, AL_RESOURCE_FILE, h);
}

AL_SERVICE static bool al_files_dir_close(al_ctx_t *ctx, al_handle_t h)
{
    return al_resource_close(ctx, AL_RESOURCE_FILE_DIR, h);
}
