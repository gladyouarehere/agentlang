/* A root cell whose state holds two arenas, one nested in a field struct
 * (DESIGN.md §7.7 reclamation walks both). Its third step grows the nested
 * arena past its capacity, fills a local arena, and then traps: the reclaim
 * must keep exactly the state block and the four referenced arena buffers. */
#include "cell_fixture.h"

#define NEST_IR H64("a1a1a1a1")
#define HS_NEST H64("a5a5a5a5")

typedef struct al_t_Item { int64_t f_v; } al_t_Item;
typedef struct al_t_Inner {
    al_arena_t f_extra;
    int64_t f_n;
} al_t_Inner;
typedef struct al_t_NestState {
    al_arena_t f_items;
    al_t_Inner f_inner;
    al_handle_t f_keep;
    int64_t f_count;
} al_t_NestState;

_Static_assert(sizeof(al_t_Item) == 8 && _Alignof(al_t_Item) == 8, "IDL layout mismatch: Item");
_Static_assert(sizeof(al_t_Inner) == 48 && _Alignof(al_t_Inner) == 8, "IDL layout mismatch: Inner");
_Static_assert(offsetof(al_t_Inner, f_n) == 40, "IDL offsetof mismatch: Inner.n");
_Static_assert(sizeof(al_t_NestState) == 104 && _Alignof(al_t_NestState) == 8, "IDL layout mismatch: NestState");
_Static_assert(offsetof(al_t_NestState, f_inner) == 40 && offsetof(al_t_NestState, f_keep) == 88 &&
               offsetof(al_t_NestState, f_count) == 96, "IDL offsetof mismatch: NestState");

enum { NT_I64, NT_U32, NT_ITEM, NT_HANDLE, NT_ARENA, NT_INNER, NT_STATE, NT_COUNT };
static const al_field_desc_t nest_item_fields[] = {{"v", NT_I64, offsetof(al_t_Item, f_v)}};
static const al_field_desc_t nest_inner_fields[] = {
    {"extra", NT_ARENA, offsetof(al_t_Inner, f_extra)},
    {"n", NT_I64, offsetof(al_t_Inner, f_n)},
};
static const al_field_desc_t nest_state_fields[] = {
    {"items", NT_ARENA, offsetof(al_t_NestState, f_items)},
    {"inner", NT_INNER, offsetof(al_t_NestState, f_inner)},
    {"keep", NT_HANDLE, offsetof(al_t_NestState, f_keep)},
    {"count", NT_I64, offsetof(al_t_NestState, f_count)},
};
static const al_type_desc_t nest_types[NT_COUNT] = {
    [NT_I64] = {AL_K_I64, 8, 8, 1, "i64", HASH_I64, 0, 0, 0, NULL, NULL},
    [NT_U32] = {AL_K_U32, 4, 4, 1, "u32", HASH_U32, 0, 0, 0, NULL, NULL},
    [NT_ITEM] = {AL_K_STRUCT, sizeof(al_t_Item), 8, 1, "Item", H64("a6a6a6a6"), 0, 1, 0, nest_item_fields, NULL},
    [NT_HANDLE] = {AL_K_HANDLE, 8, 4, 1, "Handle<Item>", H64("a7a7a7a7"), NT_ITEM, 0, 0, NULL, NULL},
    [NT_ARENA] = {AL_K_ARENA, sizeof(al_arena_t), 8, 0, "Arena<Item>", H64("a8a8a8a8"), NT_ITEM, 0, 0, NULL, NULL},
    [NT_INNER] = {AL_K_STRUCT, sizeof(al_t_Inner), 8, 0, "Inner", H64("a9a9a9a9"), 0, 2, 0, nest_inner_fields, NULL},
    [NT_STATE] = {AL_K_STRUCT, sizeof(al_t_NestState), 8, 0, "NestState", HS_NEST, 0, 4, 0, nest_state_fields, NULL},
};

enum {
    NS_INIT, NS_INIT_LOOP, NS_INIT_ALLOC, NS_INIT_EXTRA, NS_STEP, NS_STEP_COUNT, NS_STEP_KEEP,
    NS_STEP_N, NS_STEP_GROW, NS_STEP_LOOP, NS_STEP_LOCAL, NS_STEP_OOB, NS_INV, NS_DESTROY, NS_SITES
};
static const al_trap_site_t nest_sites[NS_SITES] = {
    [NS_INIT] = {"nest.init", 8, 1, "fn nest.init"},
    [NS_INIT_LOOP] = {"nest.init", 10, 5, "for i in 0..8"},
    [NS_INIT_ALLOC] = {"nest.init", 11, 9, "arena_alloc(inout s.items, Item { v: i + 1 })"},
    [NS_INIT_EXTRA] = {"nest.init", 12, 9, "arena_alloc(inout s.inner.extra, Item { v: 10 * (i + 1) })"},
    [NS_STEP] = {"nest.step", 18, 1, "fn nest.step"},
    [NS_STEP_COUNT] = {"nest.step", 19, 5, "s.count += 1"},
    [NS_STEP_KEEP] = {"nest.step", 20, 5, "s.items[s.keep].v += 1"},
    [NS_STEP_N] = {"nest.step", 21, 5, "s.inner.n += 1"},
    [NS_STEP_GROW] = {"nest.step", 23, 9, "arena_alloc(inout s.inner.extra, Item { v: s.count })"},
    [NS_STEP_LOOP] = {"nest.step", 25, 9, "for i in 0..16"},
    [NS_STEP_LOCAL] = {"nest.step", 26, 13, "arena_alloc(inout scratch, Item { v: i })"},
    [NS_STEP_OOB] = {"nest.step", 28, 13, "probe[9]"},
    [NS_INV] = {"nest.invariant", 5, 1, "invariant"},
    [NS_DESTROY] = {"nest.destroy", 32, 1, "fn nest.destroy"},
};

static const char nest_source[] =
    "struct Item { v: i64 }\nstruct Inner { extra: Arena<Item>, n: i64 }\n"
    "struct NestState { items: Arena<Item>, inner: Inner, keep: Handle<Item>, count: i64 }\n"
    "cell nest {\n    state: NestState;\n    invariant: state.count >= 0;\n}\n\n"
    "fn nest.init() -> NestState { ... }\n\nfn nest.step(inout s: NestState, dt: f64) -> void { ... }\n";
static const char nest_manifest[] =
    "{\"abi_version\":1,\"cell_name\":\"nest\",\"ir_hash\":\"" NEST_IR "\",\"state_type\":\"NestState\"}";
static const char nest_ir[] = "{\"cell\":\"nest\",\"ir_hash\":\"" NEST_IR "\"}";
static const char *const nest_invariants[] = {"state.count >= 0"};

/* items: values 1..6 with slot 1 freed and keep = slot 2; inner.extra: 8 items (full). */
static void al_ce_4_nest_init(al_ctx_t *ctx, void *out)
{
    AL_ENTER(ctx, NS_INIT);
    al_t_NestState *v_s = out;
    al_handle_t v_handles[8];
    ctx->api->arena_init(ctx, &v_s->f_items, sizeof(al_t_Item), _Alignof(al_t_Item));
    ctx->api->arena_init(ctx, &v_s->f_inner.f_extra, sizeof(al_t_Item), _Alignof(al_t_Item));
    for (int64_t v_i = 0; v_i < 8; v_i = al_add_i64(ctx, v_i, 1, NS_INIT_LOOP)) {
        al_safepoint(ctx, NS_INIT_LOOP);
        al_t_Item t1_ = {al_add_i64(ctx, v_i, 1, NS_INIT_ALLOC)};
        if (v_i < 6)
            v_handles[al_index(ctx, (size_t)v_i, 8, NS_INIT_LOOP)] =
                ctx->api->arena_alloc(ctx, &v_s->f_items, &t1_, sizeof(t1_), NS_INIT_ALLOC);
        al_t_Item t2_ = {al_mul_i64(ctx, t1_.f_v, 10, NS_INIT_EXTRA)};
        (void)ctx->api->arena_alloc(ctx, &v_s->f_inner.f_extra, &t2_, sizeof(t2_), NS_INIT_EXTRA);
    }
    (void)ctx->api->arena_free(ctx, &v_s->f_items, v_handles[1]);
    v_s->f_keep = v_handles[2];
    v_s->f_inner.f_n = 0;
    v_s->f_count = 0;
}

static void al_ce_4_nest_step(al_ctx_t *ctx, void *state, double v_dt)
{
    AL_ENTER(ctx, NS_STEP);
    al_t_NestState *v_s = state;
    (void)v_dt;
    v_s->f_count = al_add_i64(ctx, v_s->f_count, 1, NS_STEP_COUNT);
    al_t_Item *t1_ = al_arena_at(ctx, &v_s->f_items, v_s->f_keep, NS_STEP_KEEP);
    t1_->f_v = al_add_i64(ctx, t1_->f_v, 1, NS_STEP_KEEP);
    v_s->f_inner.f_n = al_add_i64(ctx, v_s->f_inner.f_n, 1, NS_STEP_N);
    if (v_s->f_count == 3) {
        al_t_Item t2_ = {v_s->f_count};
        (void)ctx->api->arena_alloc(ctx, &v_s->f_inner.f_extra, &t2_, sizeof(t2_), NS_STEP_GROW);
        al_arena_t v_scratch;
        ctx->api->arena_init(ctx, &v_scratch, sizeof(al_t_Item), _Alignof(al_t_Item));
        for (int64_t v_i = 0; v_i < 16; v_i = al_add_i64(ctx, v_i, 1, NS_STEP_LOOP)) {
            al_safepoint(ctx, NS_STEP_LOOP);
            al_t_Item t3_ = {v_i};
            (void)ctx->api->arena_alloc(ctx, &v_scratch, &t3_, sizeof(t3_), NS_STEP_LOCAL);
        }
        int64_t v_probe[4] = {0};
        v_s->f_count = al_add_i64(ctx, v_s->f_count, v_probe[al_index(ctx, 9, 4, NS_STEP_OOB)], NS_STEP_OOB);
    }
}

static int32_t al_ce_4_nest_invariants(al_ctx_t *ctx, const void *state)
{
    AL_ENTER(ctx, NS_INV);
    const al_t_NestState *v_state = state;
    if (!(v_state->f_count >= 0)) return 0;
    return -1;
}

static void al_ce_4_nest_destroy(al_ctx_t *ctx, void *state)
{
    AL_ENTER(ctx, NS_DESTROY);
    al_t_NestState *v_s = state;
    ctx->api->arena_destroy(ctx, &v_s->f_inner.f_extra);
    ctx->api->arena_destroy(ctx, &v_s->f_items);
}

static const al_cell_descriptor_t nest_descriptor = {
    .abi_version = AL_RT_ABI_VERSION,
    .descriptor_size = sizeof(al_cell_descriptor_t),
    .cell_name = "nest",
    .ir_hash = NEST_IR,
    .state_type_hash = HS_NEST,
    .manifest_json = nest_manifest,
    .ir_json = nest_ir,
    .source_al = nest_source,
    .types = nest_types,
    .type_count = NT_COUNT,
    .state_type = NT_STATE,
    .trap_sites = nest_sites,
    .trap_site_count = NS_SITES,
    .invariants = nest_invariants,
    .invariant_count = 1,
    .init = al_ce_4_nest_init,
    .step = al_ce_4_nest_step,
    .destroy = al_ce_4_nest_destroy,
    .check_invariants = al_ce_4_nest_invariants,
};

const al_cell_descriptor_t *al_cell_describe(void)
{
    return &nest_descriptor;
}
