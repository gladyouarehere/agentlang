/* Code-only flock patch (base F1) whose step mutates the state's arena in place
 * (every x += 1, the focus slot freed, five new items: two reuse free slots,
 * two fill the spare capacity, the fifth regrows both buffers) and then traps: probation must restore an independent clone. */
#include "agentlang_rt.h"

#define al_cell_describe al_fx_base_describe
const al_cell_descriptor_t *al_fx_base_describe(void);
#define FIXTURE_FLOCK
#define FLOCK_IR H64("fe1fe1fe")
#define FLOCK_BASE IR_F1
#define FLOCK_STEP FSTEP_GROW
#include "cell_fixture.h"
#undef al_cell_describe

static void al_ce_5_flock_growtrap_step(al_ctx_t *ctx, void *state, double v_dt)
{
    AL_ENTER(ctx, FS_STEP);
    al_t_FlockState *v_s = state;
    (void)v_dt;
    al_fn_grow(ctx, v_s);
    (void)ctx->api->arena_free(ctx, &v_s->f_items, v_s->f_focus);
    for (int64_t v_i = 0; v_i < 5; v_i = al_add_i64(ctx, v_i, 1, FS_STEP_LOOP)) {
        al_safepoint(ctx, FS_STEP_LOOP);
        al_t_Point t1_ = {0};
        t1_.f_x = al_add_i64(ctx, v_i, 100, FS_STEP_X);
        (void)ctx->api->arena_alloc(ctx, &v_s->f_items, &t1_, sizeof(t1_), FS_STEP_LOCAL);
    }
    v_s->f_count = al_add_i64(ctx, v_s->f_count, 1, FS_STEP_COUNT);
    al_trap(ctx, AL_TRAP_ASSERT, FS_STEP_ASSERT);
}

static al_cell_descriptor_t growtrap_descriptor;

const al_cell_descriptor_t *al_cell_describe(void)
{
    growtrap_descriptor = *al_fx_base_describe();
    growtrap_descriptor.step = al_ce_5_flock_growtrap_step;
    return &growtrap_descriptor;
}
