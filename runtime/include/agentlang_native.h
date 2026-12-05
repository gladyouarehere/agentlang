#ifndef AGENTLANG_NATIVE_H
#define AGENTLANG_NATIVE_H

/* Bindings of the native-service closure (runtime/qualification/README.md).
 *
 * check.py bounds the stack of every function a cell can reach from the final
 * machine code. A sanitizer build of the production host can be qualified
 * only if that closure never enters a sanitizer runtime: its checks and
 * reports, and its interceptors of mmap, munmap, siglongjmp and _exit, make
 * indirect calls whose stack use has no bound.
 *
 * In a sanitizer build the Makefile compiles the host's own copy of the
 * runtime, and services.c, with AL_SANITIZED_SERVICES; the allocator (arena.c,
 * domain.c) and services.c without any instrumentation. There:
 *   AL_SERVICE              leaves a closure function uninstrumented;
 *   AL_LANDING_JUMPER       also keeps it out of line: check.py accepts the
 *                           landing jump only inside the guard's own jumpers;
 *   al_landing_t, AL_LANDING_SET, AL_LANDING_JUMP
 *                           arm and take the guard's landing with the
 *                           compiler's own nonlocal goto, not libc's
 *                           siglongjmp (intercepted);
 *   AL_SYS_MMAP, AL_SYS_MUNMAP
 *                           map domain blocks with the system call itself, not
 *                           with the intercepted libc wrappers;
 *   AL_EXIT                 is _Exit, the same libc code as _exit, which the
 *                           sanitizer runtime does not intercept.
 * Everywhere else (release builds, and the fully instrumented runtime that the
 * tests link) they are the plain libc spellings, so a release build is
 * unchanged. Linux stream I/O uses the system calls directly to avoid libc's
 * cancellation machinery and sanitizer interceptors on the cell stack. */

#ifdef __linux__
#include <sys/syscall.h>
long syscall(long number, ...);
#define AL_SYS_READ(fd, buf, len) syscall(SYS_read, (fd), (buf), (len))
#define AL_SYS_WRITE(fd, buf, len) syscall(SYS_write, (fd), (buf), (len))
#else
#define AL_SYS_READ read
#define AL_SYS_WRITE write
#endif

#ifdef AL_SANITIZED_SERVICES
#include <stdlib.h>
#include <sys/types.h>

#define AL_SERVICE __attribute__((no_sanitize("address", "undefined")))
#define AL_LANDING_JUMPER __attribute__((no_sanitize("address", "undefined"), noinline))
/* __builtin_setjmp saves the frame and stack pointers and the landing
 * address; the signal mask is not saved, as with sigsetjmp(landing, 0). */
typedef void *al_landing_t[5];
#define AL_LANDING_SET(landing) __builtin_setjmp(landing)
#define AL_LANDING_JUMP(landing) __builtin_longjmp(landing, 1)
#define AL_SYS_MMAP(addr, len, prot, flags, fd, off) \
    ((void *)syscall(SYS_mmap, (addr), (len), (prot), (flags), (fd), (off_t)(off)))
#define AL_SYS_MUNMAP(addr, len) syscall(SYS_munmap, (addr), (len))
#define AL_EXIT _Exit
#else
#define AL_SERVICE
#define AL_LANDING_JUMPER
#define al_landing_t sigjmp_buf
#define AL_LANDING_SET(landing) sigsetjmp(landing, 0)
#define AL_LANDING_JUMP(landing) siglongjmp(landing, 1)
#define AL_SYS_MMAP mmap
#define AL_SYS_MUNMAP munmap
#define AL_EXIT _exit
#endif

#endif
