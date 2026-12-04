#include "unit_fixture.h"

static const al_type_desc_t types[] = {
    {AL_K_USIZE, 8, 8, 1, "usize", H64("bd000019"), 0, 0, 0, NULL, NULL},
};
static const al_import_t imports[] = {{"al_log_str", "fn al_log_str(in str) caps [log] -> void", "log"}};
static const al_trap_site_t sites[] = {{"<exec>", 1, 1, "change"}, {"<exec>", 2, 3, "assert false"},
                                       {"<exec>", 3, 4, "while true"}, {"<exec>", 4, 5, "arena_alloc"}};

static void exec(al_ctx_t *ctx, void *state, void *out)
{
    AL_ENTER(ctx, 0);
    unit_state_t *s = state;
    int64_t outcome = s->amount % 4;
    ((void (*)(al_ctx_t *, al_str_t))ctx->imports[0])(ctx, (al_str_t){"unit-exec", 9});
    s->amount = outcome == 3 ? -1 : al_add_i64(ctx, s->amount, 4, 0);
    *(int64_t *)al_arena_at(ctx, &s->items, (al_handle_t){0, 1}, 0) = 77;
    (void)ctx->api->arena_free(ctx, &s->items, (al_handle_t){2, 1});
    for (int64_t i = 0; i < 8; ++i) {
        al_safepoint(ctx, 3);
        (void)ctx->api->arena_alloc(ctx, &s->items, &i, sizeof(i), 3);
    }
    al_arena_t local;
    ctx->api->arena_init(ctx, &local, sizeof(int64_t), _Alignof(int64_t));
    (void)ctx->api->arena_alloc(ctx, &local, &outcome, sizeof(outcome), 3);
    if (outcome == 1) al_trap(ctx, AL_TRAP_ASSERT, 1);
    if (outcome == 2)
        for (;;) al_safepoint(ctx, 2);
    ctx->api->arena_destroy(ctx, &local);
    *(size_t *)out = s->items.len;
}

static const al_unit_descriptor_t descriptor = {
    .abi_version = AL_RT_ABI_VERSION, .descriptor_size = sizeof(al_unit_descriptor_t),
    .kind = AL_UNIT_EXEC, .cell_name = UNIT_NAME, .base_ir_hash = UNIT_IR2,
    .state_type_hash = UNIT_STATE, .source = UNIT_EXEC_SOURCE,
    .types = types, .type_count = 1, .result_type = 0,
    .trap_sites = sites, .trap_site_count = sizeof(sites) / sizeof(sites[0]),
    .imports = imports, .import_count = 1, .run_exec = exec,
};

const al_unit_descriptor_t *al_unit_describe(void) { return &descriptor; }
