#ifndef AGENTLANG_GUARD_H
#define AGENTLANG_GUARD_H

#include "agentlang_rt.h"
#include <signal.h>

#ifndef AL_GUARD_FORCE_SIGNAL
#define AL_GUARD_FORCE_SIGNAL SIGUSR2
#endif

enum { AL_GUARD_OK, AL_GUARD_TRAP, AL_GUARD_SIGNAL };

/* Site of the stack check on the guard's own frame before the guarded call.
 * It is never an index into a trap-site table. */
#define AL_GUARD_DISPATCH_SITE UINT32_MAX

typedef struct al_guard al_guard_t;
typedef void (*al_guard_fn)(al_ctx_t *ctx, void *arg);
typedef struct al_guard_result {
    uint32_t kind, code, site;
    int signo;
    bool tainted, forced;
    uint64_t elapsed_ns;
} al_guard_result_t;

/* Create, run and destroy on the same dedicated pthread. Zero selects its full
 * writable stack; a smaller budget still has to accommodate the ABI reserve.
 * Host/provider native stack use must be qualified for the linked profile. */
al_guard_t *al_guard_create(al_ctx_t *ctx, size_t usable_stack_bytes);
void al_guard_destroy(al_guard_t *guard);
void al_guard_run(al_guard_t *guard, al_guard_fn fn, void *arg,
                  uint32_t deadline_ms, al_guard_result_t *out);
_Noreturn void al_guard_trap(al_ctx_t *ctx, uint32_t code, uint32_t site);
void al_guard_safepoint(al_ctx_t *ctx, uint32_t site);
/* __stack_chk_fail of the production host: leaves an armed activation on this
 * thread as a tier-2 SIGABRT fault; returns when none is armed here. */
void al_guard_stack_smash(void);
/* May be called from other threads until destroy starts. */
bool al_guard_request(al_guard_t *guard, uint32_t poll_flags);
void al_guard_set_grace(al_guard_t *guard, uint32_t ms);

#endif
