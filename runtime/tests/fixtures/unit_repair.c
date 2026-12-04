#include "unit_fixture.h"

static void exec(al_ctx_t *ctx, void *state, void *out)
{
    AL_ENTER(ctx, 0);
    (void)out;
    ((unit_state_t *)state)->amount = 3;
}

static const al_unit_descriptor_t descriptor = {
    .abi_version = AL_RT_ABI_VERSION, .descriptor_size = sizeof(al_unit_descriptor_t),
    .kind = AL_UNIT_EXEC, .cell_name = UNIT_NAME, .base_ir_hash = UNIT_IR2,
    .state_type_hash = UNIT_STATE, .source = UNIT_REPAIR_SOURCE,
    .result_type = UINT32_MAX, .run_exec = exec,
};

const al_unit_descriptor_t *al_unit_describe(void) { return &descriptor; }
