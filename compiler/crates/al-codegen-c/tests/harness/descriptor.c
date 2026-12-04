#include "agentlang_rt.h"

#include <assert.h>
#include <setjmp.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    uint8_t ticks;
    uint64_t value;
} state_t;

_Static_assert(offsetof(state_t, value) > 1, "the fixture needs padding");

static const uint64_t matching_input[] = {UINT64_C(0x100000007), 9, 13};
static const uint64_t distinct_input[] = {3, 5, 7};
enum { STEPS = sizeof matching_input / sizeof *matching_input };

typedef struct {
    al_ctx_t ctx;
    al_fnptr_t imports[2];
    unsigned char *state;
    const uint64_t *input;
    const char *text;
    size_t text_len, reads, logs;
    jmp_buf *handler;
    uint32_t trap_code, trap_site;
} instance_t;

static uint64_t recorded_clock(al_ctx_t *ctx)
{
    instance_t *p = ctx->host;
    assert(p->reads < STEPS);
    return p->input[p->reads++];
}

static uint64_t alternate_clock(al_ctx_t *ctx)
{
    return 100 + recorded_clock(ctx);
}

static void log_text(al_ctx_t *ctx, al_str_t text)
{
    instance_t *p = ctx->host;
    assert(text.len == p->text_len);
    assert(memcmp(text.ptr, p->text, text.len) == 0);
    p->logs++;
}

static void trap(al_ctx_t *ctx, uint32_t code, uint32_t site)
{
    instance_t *p = ctx->host;
    assert(p->handler);
    p->trap_code = code;
    p->trap_site = site;
    longjmp(*p->handler, 1);
}

static const al_host_api_t api = {
    .abi_version = AL_RT_ABI_VERSION,
    .api_size = sizeof api,
    .trap = trap,
};

static void start(const al_cell_descriptor_t *d, instance_t *p, bool distinct)
{
    assert(d->import_count == 2);
    for (size_t i = 0; i < d->import_count; i++) {
        const char *name = d->imports[i].name;
        if (strcmp(name, "al_clock_now_ns") == 0) {
            p->imports[i] = (al_fnptr_t)(distinct ? alternate_clock : recorded_clock);
        } else {
            assert(strcmp(name, "al_log_str") == 0);
            p->imports[i] = (al_fnptr_t)log_text;
        }
    }
    p->ctx.api = &api;
    p->ctx.imports = p->imports;
    p->ctx.host = p;
    p->input = distinct ? distinct_input : matching_input;
    p->text = distinct ? "x\0yz" : "a\0b";
    p->text_len = distinct ? 4 : 3;
    p->state = malloc(sizeof(state_t));
    assert(p->state);
    d->init(&p->ctx, p->state);
    assert(d->check_invariants(&p->ctx, p->state) == -1);
}

static void step(const al_cell_descriptor_t *d, instance_t *p, double dt)
{
    jmp_buf handler;
    p->handler = &handler;
    if (setjmp(handler) == 0) d->step(&p->ctx, p->state, dt);
    p->handler = NULL;
}

static void expect(const instance_t *p, size_t ticks, uint64_t value, uint32_t code)
{
    state_t state;
    memcpy(&state, p->state, sizeof state);
    assert(state.ticks == ticks && state.value == value);
    assert(p->reads == ticks && p->logs == ticks);
    assert(p->trap_code == code);
}

static void pad(instance_t *p, int byte)
{
    /* Only the gap between the u8 and u64 differs; all AgentLang values stay equal. */
    memset(p->state + 1, byte, offsetof(state_t, value) - 1);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    const bool determinism = strcmp(argv[1], "determinism") == 0;
    assert(determinism || strcmp(argv[1], "abi") == 0);
    const al_cell_descriptor_t *d = al_cell_describe();
    assert(d->abi_version == AL_RT_ABI_VERSION && d->descriptor_size == sizeof *d);
    assert(d->state_type < d->type_count && d->types[d->state_type].size == sizeof(state_t));
    assert(d->invariant_count == 2);

    instance_t a = {0}, b = {0}, c = {0};
    start(d, &a, false);
    start(d, &c, true);
    expect(&a, 0, 1, 0);
    expect(&c, 0, 1, 0);
    if (determinism) {
        start(d, &b, false);
        expect(&b, 0, 1, 0);
    }

    uint64_t matching_value = 1, distinct_value = 1;
    const size_t steps = determinism ? STEPS : 1;
    for (size_t i = 0; i < steps; i++) {
        if (determinism) {
            pad(&a, 0x55);
            pad(&b, 0xaa);
        }
        step(d, &a, 1.0);
        step(d, &c, 2.0);
        matching_value += matching_input[i] + 1;
        distinct_value += distinct_input[i] + 102;

        const uint32_t code = i + 1 == STEPS ? AL_TRAP_DIV_ZERO : 0;
        if (determinism) {
            step(d, &b, 1.0);
            expect(&b, i + 1, matching_value, code);
            if (code) {
                assert(a.trap_site == b.trap_site && a.trap_site < d->trap_site_count);
                const al_trap_site_t *site = &d->trap_sites[a.trap_site];
                assert(strcmp(site->fn, "counter.step") == 0);
                assert(strcmp(site->what, "s.value / divisor") == 0);
            }
        }
        expect(&a, i + 1, matching_value, code);
        expect(&c, i + 1, distinct_value, 0);
    }

    free(a.state);
    free(b.state);
    free(c.state);
    return 0;
}
