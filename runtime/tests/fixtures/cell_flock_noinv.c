/* Code-only flock repair (base F1) with an empty invariant table: the candidate's
 * own (empty) table is what the pre-commit gate and probation check. */
#include "agentlang_rt.h"

#define al_cell_describe al_fx_base_describe
const al_cell_descriptor_t *al_fx_base_describe(void);
#define FIXTURE_FLOCK
#define FLOCK_IR H64("f0f0f0f0")
#define FLOCK_BASE IR_F1
#define FLOCK_STEP FSTEP_GROW
#include "cell_fixture.h"
#undef al_cell_describe

static int32_t al_ce_5_flock_noinv_invariants(al_ctx_t *ctx, const void *state)
{
    AL_ENTER(ctx, FS_INV);
    (void)state;
    return -1;
}

static al_cell_descriptor_t noinv_descriptor;

const al_cell_descriptor_t *al_cell_describe(void)
{
    noinv_descriptor = *al_fx_base_describe();
    noinv_descriptor.invariants = NULL;
    noinv_descriptor.invariant_count = 0;
    noinv_descriptor.check_invariants = al_ce_5_flock_noinv_invariants;
    return &noinv_descriptor;
}
