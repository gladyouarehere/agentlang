#define _XOPEN_SOURCE 700
#include <signal.h>
#include "unit_fixture.h"

static void eval(al_ctx_t *ctx, const void *state, void *out)
{
    AL_ENTER(ctx, 0);
    (void)out;
    /* Model a native fault, with and without damage to the live state. */
    unit_state_t *s = (unit_state_t *)state;
    if (s->amount == 5) s->items.len = UINT32_MAX;
    raise(SIGABRT);
}

static const al_type_desc_t types[] = {
    {AL_K_I64, 8, 8, 1, "i64", HASH_I64, 0, 0, 0, NULL, NULL},
};
static const al_unit_descriptor_t descriptor = {
    .abi_version = AL_RT_ABI_VERSION, .descriptor_size = sizeof(al_unit_descriptor_t),
    .kind = AL_UNIT_EVAL, .cell_name = UNIT_NAME, .base_ir_hash = UNIT_IR2,
    .state_type_hash = UNIT_STATE, .source = "state.amount",
    .types = types, .type_count = 1, .result_type = 0, .run_eval = eval,
};

const al_unit_descriptor_t *al_unit_describe(void) { return &descriptor; }
