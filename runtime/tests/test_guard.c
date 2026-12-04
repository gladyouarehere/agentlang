#define _XOPEN_SOURCE 700
#define _DEFAULT_SOURCE
#include "agentlang_guard.h"
#include "agentlang_host_base.h"
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

enum {
    SITE_TRAP = 100, SITE_LOOP = 200, SITE_BRANCH, SITE_STACK, SITE_HEALTHY,
    MS = 1000000, STACK_BYTES = 2 * 1024 * 1024,
    MASK_SENTINEL = AL_GUARD_FORCE_SIGNAL == SIGTERM ? SIGUSR1 : SIGTERM,
    STACK_RESERVE = 2 * AL_STACK_FRAME_MAX + AL_STACK_HOST_MAX
};

static const al_host_api_t api = {
    .abi_version = AL_RT_ABI_VERSION,
    .api_size = sizeof(al_host_api_t),
    .trap = al_guard_trap,
    .safepoint = al_guard_safepoint,
};

static uint64_t clock_ns(clockid_t clock) {
    struct timespec time;
    assert(clock_gettime(clock, &time) == 0);
    return (uint64_t)time.tv_sec * UINT64_C(1000000000) + (uint64_t)time.tv_nsec;
}

static void healthy(al_ctx_t *ctx, void *arg) {
    al_stack_check(ctx, SITE_HEALTHY);
    al_safepoint(ctx, SITE_HEALTHY);
    ++*(unsigned *)arg;
}

static void expect_healthy(al_guard_t *guard, bool tainted) {
    al_guard_result_t out;
    unsigned entered = 0;
    al_guard_run(guard, healthy, &entered, 0, &out);
    assert(out.kind == AL_GUARD_OK && !out.forced && out.tainted == tainted);
    assert(entered == 1);
}

static void expect_trap(const al_guard_result_t *out, uint32_t code, uint32_t site) {
    assert(out->kind == AL_GUARD_TRAP && out->code == code && out->site == site);
    assert(!out->tainted && !out->forced);
}

static void trap(al_ctx_t *ctx, void *arg) {
    uint32_t code = *(const uint32_t *)arg;
    al_trap(ctx, code, SITE_TRAP + code);
}

static void test_traps(al_guard_t *guard) {
    uint32_t codes[] = {
        AL_TRAP_INT_OVERFLOW, AL_TRAP_DIV_ZERO, AL_TRAP_SHIFT_RANGE,
        AL_TRAP_CAST_RANGE, AL_TRAP_INDEX_OOB, AL_TRAP_STALE_HANDLE,
        AL_TRAP_UNWRAP_NONE, AL_TRAP_ASSERT, AL_TRAP_OOM, AL_TRAP_STACK_OVERFLOW,
        AL_TRAP_DEADLINE, AL_TRAP_INTERRUPT, AL_TRAP_INVALID_STATE,
    };
    for (size_t i = 0; i < sizeof(codes) / sizeof(*codes); ++i) {
        al_guard_result_t out;
        al_guard_run(guard, trap, &codes[i], 0, &out);
        expect_trap(&out, codes[i], SITE_TRAP + codes[i]);
    }
}

static void rendezvous(pthread_barrier_t *barrier) {
    int rc = pthread_barrier_wait(barrier);
    assert(rc == 0 || rc == PTHREAD_BARRIER_SERIAL_THREAD);
}

static void poll_loop(al_ctx_t *ctx, void *arg) {
    if (arg) rendezvous(arg);
    for (;;) al_safepoint(ctx, SITE_LOOP);
}

static __attribute__((noinline)) uint64_t branch(al_ctx_t *ctx, unsigned depth) {
    al_stack_check(ctx, SITE_BRANCH);
    al_safepoint(ctx, SITE_BRANCH);
    if (depth == 0) return 1;
    uint64_t left = branch(ctx, depth - 1);
    uint64_t right = branch(ctx, depth - 1);
    return left + right;
}

static void branch_entry(al_ctx_t *ctx, void *arg) {
    *(uint64_t *)arg = branch(ctx, 64);
}

static void past_old_deadline(al_ctx_t *ctx, void *arg) {
    (void)arg;
    uint64_t until = clock_ns(CLOCK_MONOTONIC) + 75 * MS;
    do {
        al_safepoint(ctx, SITE_LOOP);
    } while (clock_ns(CLOCK_MONOTONIC) < until);
}

static void test_watchdog(al_guard_t *guard) {
    al_guard_result_t out;
    al_guard_run(guard, poll_loop, NULL, 50, &out);
    expect_trap(&out, AL_TRAP_DEADLINE, SITE_LOOP);
    assert(out.elapsed_ns >= 50 * MS && out.elapsed_ns < 100 * MS);

    uint64_t sum;
    al_guard_run(guard, branch_entry, &sum, 50, &out);
    expect_trap(&out, AL_TRAP_DEADLINE, SITE_BRANCH);
    assert(out.elapsed_ns >= 50 * MS);

    unsigned entered = 0;
    al_guard_run(guard, healthy, &entered, 50, &out);
    assert(out.kind == AL_GUARD_OK && entered == 1);
    uint64_t before = clock_ns(CLOCK_MONOTONIC);
    al_guard_run(guard, past_old_deadline, NULL, 0, &out);
    assert(out.kind == AL_GUARD_OK && !out.tainted && !out.forced);
    assert(out.elapsed_ns >= 75 * MS && out.elapsed_ns <= clock_ns(CLOCK_MONOTONIC) - before);
}

typedef struct requests {
    al_guard_t *guard;
    pthread_barrier_t barrier;
} requests_t;

static const uint32_t poll_flags[] = {AL_POLL_INTERRUPT, AL_POLL_DEADLINE};

static void *requester(void *arg) {
    requests_t *r = arg;
    rendezvous(&r->barrier);
    assert(al_guard_request(r->guard, AL_POLL_INTERRUPT));

    for (size_t i = 0; i < sizeof(poll_flags) / sizeof(*poll_flags); ++i) {
        for (unsigned trapping = 0; trapping < 2; ++trapping) {
            rendezvous(&r->barrier);
            assert(al_guard_request(r->guard, poll_flags[i]));
            rendezvous(&r->barrier);
            /* This request races the exit; either return value is valid. */
            (void)al_guard_request(r->guard, poll_flags[i]);
            rendezvous(&r->barrier);
            assert(!al_guard_request(r->guard, poll_flags[i]));
            rendezvous(&r->barrier);
        }
    }
    return NULL;
}

typedef struct pending_exit {
    pthread_barrier_t *barrier;
    bool trapping;
} pending_exit_t;

static void exit_with_pending_poll(al_ctx_t *ctx, void *arg) {
    const pending_exit_t *exit = arg;
    rendezvous(exit->barrier);
    rendezvous(exit->barrier);
    if (exit->trapping) al_trap(ctx, AL_TRAP_ASSERT, SITE_TRAP);
}

static void test_requests(al_guard_t *guard) {
    requests_t r = {.guard = guard};
    assert(pthread_barrier_init(&r.barrier, NULL, 2) == 0);
    pthread_t thread;
    assert(pthread_create(&thread, NULL, requester, &r) == 0);

    al_guard_result_t out;
    al_guard_run(guard, poll_loop, &r.barrier, 0, &out);
    expect_trap(&out, AL_TRAP_INTERRUPT, SITE_LOOP);

    for (size_t i = 0; i < sizeof(poll_flags) / sizeof(*poll_flags); ++i) {
        for (unsigned trapping = 0; trapping < 2; ++trapping) {
            pending_exit_t exit = {.barrier = &r.barrier, .trapping = trapping != 0};
            al_guard_run(guard, exit_with_pending_poll, &exit, 0, &out);
            if (trapping) expect_trap(&out, AL_TRAP_ASSERT, SITE_TRAP);
            else assert(out.kind == AL_GUARD_OK && !out.tainted && !out.forced);
            rendezvous(&r.barrier); /* Disarmed before the idle request. */
            rendezvous(&r.barrier); /* The idle request completed before next arm. */
            expect_healthy(guard, false);
        }
    }
    assert(pthread_join(thread, NULL) == 0);
    assert(pthread_barrier_destroy(&r.barrier) == 0);
}

typedef struct stack_probe {
    size_t bytes;
    uintptr_t frame, last_pass;
} stack_probe_t;

static __attribute__((noinline)) unsigned char checked_frames(al_ctx_t *ctx,
                                                              stack_probe_t *probe,
                                                              unsigned depth) {
    /* Keep a large physical frame even with ASan's fake stack enabled. */
    volatile unsigned char pad[probe->bytes];
    probe->frame = (uintptr_t)__builtin_frame_address(0);
    al_stack_check(ctx, SITE_STACK);
    probe->last_pass = probe->frame;
    al_safepoint(ctx, SITE_STACK);
    pad[0] = (unsigned char)depth;
    pad[probe->bytes - 1] = 1;
    __asm__ volatile ("" : : "r"(&pad) : "memory");
    if (depth == 0) return pad[0];
    unsigned char below = checked_frames(ctx, probe, depth - 1);
    return (unsigned char)(below ^ pad[0] ^ pad[probe->bytes - 1]);
}

static void checked_entry(al_ctx_t *ctx, void *arg) {
    (void)checked_frames(ctx, arg, 1024);
}

static void test_stack(al_guard_t *guard, al_ctx_t *ctx, uintptr_t high) {
    al_guard_result_t out;
    stack_probe_t probe = {.bytes = 60 * 1024};
    uintptr_t limit = ctx->stack_limit;
    al_guard_run(guard, checked_entry, &probe, 0, &out);
    expect_trap(&out, AL_TRAP_STACK_OVERFLOW, SITE_STACK);
    assert(probe.last_pass >= limit && probe.frame < limit);
    assert(probe.last_pass - probe.frame >= probe.bytes);
    assert(probe.last_pass - probe.frame <= AL_STACK_FRAME_MAX);
    expect_healthy(guard, false);

    ctx->stack_limit = high;
    unsigned entered = 0;
    al_guard_run(guard, healthy, &entered, 0, &out);
    expect_trap(&out, AL_TRAP_STACK_OVERFLOW, AL_GUARD_DISPATCH_SITE);
    assert(entered == 0);
    ctx->stack_limit = limit;
    expect_healthy(guard, false);
}

static void raise_signal(al_ctx_t *ctx, void *arg) {
    (void)ctx;
    assert(raise(*(const int *)arg) == 0);
}

/* Let the CPU fault rather than the sanitizer diagnosing intentional native UB. */
static __attribute__((no_sanitize("address", "undefined"))) void
null_read(al_ctx_t *ctx, void *arg) {
    (void)ctx;
    (void)*(volatile const unsigned char *)arg;
}

/* This unchecked native frame must hit the mapped guard page, not a fake stack. */
static __attribute__((noinline, no_sanitize("address"))) void
unchecked_frames(al_ctx_t *ctx, void *arg) {
    size_t *remaining = arg;
    if (*remaining == 0) return;
    --*remaining;
    volatile unsigned char pad[4096];
    pad[0] = 0;
    __asm__ volatile ("" : : "r"(&pad) : "memory");
    unchecked_frames(ctx, arg);
    (void)pad[0];
}

static void abort_entry(al_ctx_t *ctx, void *arg) {
    (void)ctx;
    (void)arg;
    abort();
}

#if defined(__x86_64__)
static void divide_by_zero(al_ctx_t *ctx, void *arg) {
    (void)ctx;
    (void)arg;
    int quotient = 1;
    __asm__ volatile ("cltd\n\tidivl %%ecx" : "+a"(quotient) : "c"(0) : "edx", "cc");
}
#endif

static void no_poll(al_ctx_t *ctx, void *arg) {
    (void)ctx;
    (void)arg;
    for (;;) {}
}

static void expect_signal(const al_guard_result_t *out, int signo, bool forced) {
    assert(out->kind == AL_GUARD_SIGNAL && out->signo == signo && out->tainted);
    assert(out->forced == forced);
    sigset_t mask;
    assert(pthread_sigmask(SIG_SETMASK, NULL, &mask) == 0);
    assert(sigismember(&mask, signo) == 0 && sigismember(&mask, MASK_SENTINEL) == 1);
}

static void twice(al_guard_t *guard, al_guard_fn fn, void *arg, int signo) {
    for (unsigned i = 0; i < 2; ++i) {
        al_guard_result_t out;
        al_guard_run(guard, fn, arg, 0, &out);
        expect_signal(&out, signo, false);
    }
}

static void test_signals(al_guard_t *guard) {
    sigset_t blocked, previous;
    assert(sigemptyset(&blocked) == 0 && sigaddset(&blocked, MASK_SENTINEL) == 0);
    assert(pthread_sigmask(SIG_BLOCK, &blocked, &previous) == 0);
    int raised[] = {SIGSEGV, SIGBUS, SIGILL};
    for (size_t i = 0; i < sizeof(raised) / sizeof(*raised); ++i)
        twice(guard, raise_signal, &raised[i], raised[i]);
    twice(guard, null_read, NULL, SIGSEGV);
    size_t remaining = SIZE_MAX;
    twice(guard, unchecked_frames, &remaining, SIGSEGV);
    twice(guard, abort_entry, NULL, SIGABRT);
#if defined(__x86_64__)
    twice(guard, divide_by_zero, NULL, SIGFPE);
#endif

    al_guard_result_t out;
    al_guard_run(guard, no_poll, NULL, 20, &out);
    expect_signal(&out, AL_GUARD_FORCE_SIGNAL, true);
    assert(out.elapsed_ns >= 120 * MS);
    al_guard_set_grace(guard, 20);
    al_guard_run(guard, no_poll, NULL, 20, &out);
    expect_signal(&out, AL_GUARD_FORCE_SIGNAL, true);
    assert(out.elapsed_ns >= 40 * MS && out.elapsed_ns < 120 * MS);
    assert(pthread_sigmask(SIG_SETMASK, &previous, NULL) == 0);
    expect_healthy(guard, true);
}

static void test_unguarded_signal(void) {
    pid_t pid = fork();
    assert(pid >= 0);
    if (pid == 0) {
        (void)raise(SIGSEGV);
        _exit(EXIT_FAILURE);
    }
    int status;
    pid_t waited;
    do {
        waited = waitpid(pid, &status, 0);
    } while (waited < 0 && errno == EINTR);
    assert(waited == pid && WIFSIGNALED(status) && WTERMSIG(status) == SIGSEGV);
}

/* Disarming and the watchdog may lock; only the cell's entry path must not. */
static _Thread_local bool entering;
int __real_pthread_mutex_lock(pthread_mutex_t *mutex);
int __wrap_pthread_mutex_lock(pthread_mutex_t *mutex) {
    assert(!entering);
    return __real_pthread_mutex_lock(mutex);
}

static void trap_with_changed_mask(al_ctx_t *ctx, void *arg) {
    al_stack_check(ctx, SITE_HEALTHY);
    al_safepoint(ctx, SITE_HEALTHY);
    entering = false;
    assert(pthread_sigmask(SIG_BLOCK, arg, NULL) == 0);
    al_trap(ctx, AL_TRAP_ASSERT, SITE_TRAP);
}

static void test_fast_path(al_guard_t *guard) {
    sigset_t sentinel, previous, after;
    assert(sigemptyset(&sentinel) == 0 && sigaddset(&sentinel, MASK_SENTINEL) == 0);
    assert(pthread_sigmask(SIG_UNBLOCK, &sentinel, &previous) == 0);
    al_guard_result_t out;
    entering = true;
    al_guard_run(guard, trap_with_changed_mask, &sentinel, 0, &out);
    expect_trap(&out, AL_TRAP_ASSERT, SITE_TRAP);
    /* A landing armed with sigsetjmp(env, 1) would undo the callback's mask. */
    assert(pthread_sigmask(SIG_SETMASK, &previous, &after) == 0);
    assert(sigismember(&after, MASK_SENTINEL) == 1);
}

static void *cell_thread(void *arg) {
    uintptr_t low = (uintptr_t)arg, high = low + STACK_BYTES;
    al_ctx_host_t host = {0};
    al_ctx_t ctx = {.api = &api, .host = &host};
    stack_t previous, current;
    assert(sigaltstack(NULL, &previous) == 0);
    assert(!al_guard_create(&ctx, STACK_RESERVE));
    al_guard_t *guard = al_guard_create(&ctx, 0);
    assert(guard && host.guard == guard);
    assert(ctx.stack_limit >= low + STACK_RESERVE && ctx.stack_limit < high);
    assert(sigaltstack(NULL, &current) == 0);
    assert(!(current.ss_flags & SS_DISABLE) && current.ss_size >= 64 * 1024);

    expect_healthy(guard, false);
    test_traps(guard);
    test_watchdog(guard);
    test_requests(guard);
    test_stack(guard, &ctx, high);
    test_fast_path(guard);
    test_unguarded_signal();
    test_signals(guard);
    al_guard_destroy(guard);
    assert(sigaltstack(NULL, &current) == 0);
    assert((current.ss_flags & SS_DISABLE) == (previous.ss_flags & SS_DISABLE));
    if (!(previous.ss_flags & SS_DISABLE))
        assert(current.ss_sp == previous.ss_sp && current.ss_size == previous.ss_size);
    return NULL;
}

static void *new_cell_thread(void *arg) {
    uintptr_t high = (uintptr_t)arg + STACK_BYTES;
    const size_t budget = STACK_BYTES / 2;
    al_ctx_host_t host = {0};
    al_ctx_t ctx = {.api = &api, .host = &host};
    al_guard_t *guard = al_guard_create(&ctx, budget);
    assert(guard && ctx.stack_limit >= high - budget + STACK_RESERVE);
    expect_healthy(guard, true);
    al_guard_destroy(guard);
    return NULL;
}

int main(void) {
    const struct rlimit no_core = {0, 0};
    assert(setrlimit(RLIMIT_CORE, &no_core) == 0);
    alarm(10); /* A regression that misses a poll or signal must not hang the suite. */

    struct sigaction old_bus, ignored_bus = {.sa_handler = SIG_IGN};
    assert(sigemptyset(&ignored_bus.sa_mask) == 0);
    assert(sigaction(SIGBUS, &ignored_bus, &old_bus) == 0);

    long page = sysconf(_SC_PAGESIZE);
    assert(page > 0);
    size_t guard_bytes = ((AL_STACK_FRAME_MAX + (size_t)page - 1) / (size_t)page) * (size_t)page;
    size_t mapping_bytes = STACK_BYTES + 2 * guard_bytes;
    unsigned char *map = mmap(NULL, mapping_bytes, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    assert(map != MAP_FAILED);
    unsigned char *stack = map + guard_bytes;
    assert(mprotect(stack, STACK_BYTES, PROT_READ | PROT_WRITE) == 0);

    pthread_attr_t attr;
    assert(pthread_attr_init(&attr) == 0);
    assert(pthread_attr_setstack(&attr, stack, STACK_BYTES) == 0);
    pthread_t thread;
    assert(pthread_create(&thread, &attr, cell_thread, stack) == 0);
    assert(pthread_join(thread, NULL) == 0);
    assert(pthread_create(&thread, &attr, new_cell_thread, stack) == 0);
    assert(pthread_attr_destroy(&attr) == 0);
    assert(pthread_join(thread, NULL) == 0);
    assert(munmap(map, mapping_bytes) == 0);

    struct sigaction restored;
    assert(sigaction(SIGBUS, NULL, &restored) == 0 && restored.sa_handler == SIG_IGN);
    assert(sigaction(SIGBUS, &old_bus, NULL) == 0);
    return 0;
}
