#define _XOPEN_SOURCE 700
#include "cell_fixture.h"

#include <pthread.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <unistd.h>

#define STATE_HASH H64("5e665e66")

typedef struct { int64_t ticks; } state_t;
enum { T_I64, T_STATE };
static const al_field_desc_t fields[] = {{"ticks", T_I64, offsetof(state_t, ticks)}};
static const al_type_desc_t types[] = {
    [T_I64] = {AL_K_I64, 8, 8, 1, "i64", HASH_I64, 0, 0, 0, NULL, NULL},
    [T_STATE] = {AL_K_STRUCT, sizeof(state_t), _Alignof(state_t), 1,
                 "ThreadProbeState", STATE_HASH, 0, 1, 0, fields, NULL},
};
enum { S_INIT, S_STEP, S_INV };
static const al_trap_site_t sites[] = {
    {"thread_probe.init", 1, 1, "init"}, {"thread_probe.step", 2, 1, "step"},
    {"thread_probe.invariant", 3, 1, "invariant"},
};

static void init(al_ctx_t *ctx, void *out)
{
    AL_ENTER(ctx, S_INIT);
    *(state_t *)out = (state_t){0};
}

static void step(al_ctx_t *ctx, void *state, double dt)
{
    AL_ENTER(ctx, S_STEP);
    (void)dt;
    const char *fd = getenv("AL_TEST_RPC_PROBE_FD");
    if (!fd) al_trap(ctx, AL_TRAP_ASSERT, S_STEP);
    int gate_fd = atoi(fd);
    pthread_t thread = pthread_self();
    char release;
    if (write(gate_fd, &thread, sizeof(thread)) != (ssize_t)sizeof(thread) ||
        recv(gate_fd, &release, 1, MSG_TRUNC) != 1 || release != '+')
        al_trap(ctx, AL_TRAP_ASSERT, S_STEP);
    state_t *s = state;
    s->ticks = al_add_i64(ctx, s->ticks, 1, S_STEP);
    if (write(gate_fd, "s", 1) != 1) al_trap(ctx, AL_TRAP_ASSERT, S_STEP);
}

static int32_t check(al_ctx_t *ctx, const void *state)
{
    AL_ENTER(ctx, S_INV);
    (void)state;
    return -1;
}

static const al_cell_descriptor_t descriptor = {
    .abi_version = AL_RT_ABI_VERSION, .descriptor_size = sizeof(al_cell_descriptor_t),
    .cell_name = "thread_probe", .ir_hash = H64("5e655e65"), .state_type_hash = STATE_HASH,
    .types = types, .type_count = sizeof(types) / sizeof(types[0]), .state_type = T_STATE,
    .trap_sites = sites, .trap_site_count = sizeof(sites) / sizeof(sites[0]),
    .init = init, .step = step, .check_invariants = check,
};

const al_cell_descriptor_t *al_cell_describe(void) { return &descriptor; }
