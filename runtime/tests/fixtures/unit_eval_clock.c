/* An eval unit that passes every descriptor gate and imports the clock: eval runs without capabilities, so E_CAP_NOT_GRANTED
 * (the eval rows of the gate table in test_unit.c; the gate fixtures are exec units). */
#include "unit_fixture.h"

static const al_type_desc_t types[] = {{AL_K_I64, 8, 8, 1, "i64", H64("bd000014"), 0, 0, 0, NULL, NULL}};
static const al_import_t imports[] = {{"al_clock_now_ns", "fn al_clock_now_ns() caps [clock] -> u64", "clock"}};

static void eval(al_ctx_t *ctx, const void *state, void *out)
{
    AL_ENTER(ctx, 0);
    *(int64_t *)out = ((const unit_state_t *)state)->amount;
}

static const al_unit_descriptor_t descriptor = {
    .abi_version = AL_RT_ABI_VERSION, .descriptor_size = sizeof(al_unit_descriptor_t),
    .kind = AL_UNIT_EVAL, .cell_name = UNIT_NAME, .base_ir_hash = UNIT_IR2,
    .state_type_hash = UNIT_STATE, .source = "state.amount",
    .types = types, .type_count = 1, .result_type = 0,
    .imports = imports, .import_count = 1, .run_eval = eval,
};

const al_unit_descriptor_t *al_unit_describe(void) { return &descriptor; }
