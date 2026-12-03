/* mini_host: run a generated cell bundle without the full host (ticket tk-b077e4).
 *
 *   mini_host CELL.so [--ticks N] [--deadline-ms N] [--dt SECONDS] [--mem-limit BYTES]
 *                     [--poke OFFSET=U32] [--wait]
 *
 * Loads the cell, implements al_host_api_t with the runtime's guard (sigsetjmp traps,
 * safepoints, deadline watchdog) and allocation-domain arenas, resolves the platform imports
 * under the cell's declared capabilities, runs init (and checks the invariants) and N steps on a
 * thread with a fixed stack mapping, and prints one JSON object: the status, the trap with its
 * site, the domain accounting, and the state through the reflective walker.
 *
 * --poke writes a u32 into the state after init (to inject an impossible enum value);
 * --wait prints {"loaded":true} after loading and waits for a line on stdin before running. */
#define _XOPEN_SOURCE 700
#define _DEFAULT_SOURCE /* MAP_ANONYMOUS and MAP_STACK */
#include "agentlang_guard.h"
#include "agentlang_host_base.h"
#include "agentlang_json.h"
#include "agentlang_mem.h"
#include "agentlang_platform.h"
#include "agentlang_reflect.h"

#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define CELL_STACK ((size_t)16 * 1024 * 1024)

typedef struct {
    const char *so_path;
    unsigned long ticks;
    unsigned deadline_ms;
    double dt;
    size_t mem_limit;
    bool poke;
    size_t poke_offset;
    uint32_t poke_value;
    bool wait;

    const al_cell_descriptor_t *d;
    al_ctx_t ctx;
    al_ctx_host_t hctx;
    al_host_api_t api;
    al_domain_t *domain;
    al_fnptr_t *imports;
    void *state;
    int32_t invariant;

    /* Outcome. */
    const char *status, *phase, *error;
    unsigned long ticks_run;
    al_guard_result_t fault;
} run_t;

static al_domain_t *ctx_domain(al_ctx_t *ctx) { return ((al_ctx_host_t *)ctx->host)->domain; }

static void api_arena_init(al_ctx_t *ctx, al_arena_t *a, uint32_t size, uint32_t align)
{
    (void)ctx;
    al_arena_init_in(a, size, align);
}

static void api_arena_destroy(al_ctx_t *ctx, al_arena_t *a) { al_arena_destroy_in(ctx_domain(ctx), a); }

static al_handle_t api_arena_alloc(al_ctx_t *ctx, al_arena_t *a, const void *elem, uint32_t size, uint32_t site)
{
    al_handle_t h;
    if (!al_arena_alloc_in(ctx_domain(ctx), a, elem, size, &h)) al_guard_trap(ctx, AL_TRAP_OOM, site);
    return h;
}

static bool api_arena_free(al_ctx_t *ctx, al_arena_t *a, al_handle_t h)
{
    (void)ctx;
    return al_arena_free_in(a, h);
}

static void api_arena_clone_shape(al_ctx_t *ctx, const al_arena_t *src, al_arena_t *dst, uint32_t size,
                                  uint32_t align, uint32_t site)
{
    if (!al_arena_clone_shape_in(ctx_domain(ctx), src, dst, size, align)) al_guard_trap(ctx, AL_TRAP_OOM, site);
}

static void call_init(al_ctx_t *ctx, void *arg)
{
    run_t *r = arg;
    r->d->init(ctx, r->state);
}

static void call_step(al_ctx_t *ctx, void *arg)
{
    run_t *r = arg;
    r->d->step(ctx, r->state, r->dt);
}

static void call_invariants(al_ctx_t *ctx, void *arg)
{
    run_t *r = arg;
    r->invariant = r->d->check_invariants(ctx, r->state);
}

static bool guarded(run_t *r, al_guard_t *g, al_guard_fn fn, const char *phase)
{
    al_guard_result_t res;
    al_guard_run(g, fn, r, r->deadline_ms, &res);
    if (res.kind == AL_GUARD_OK) return true;
    r->fault = res;
    r->phase = phase;
    return false;
}

static void *cell_thread(void *arg)
{
    run_t *r = arg;
    al_guard_t *g = al_guard_create(&r->ctx, 0);
    if (!g) {
        r->error = "cannot arm the guard";
        return NULL;
    }
    const al_type_desc_t *st = &r->d->types[r->d->state_type];
    r->state = al_domain_alloc(r->domain, st->size, st->align);
    if (!r->state) {
        r->error = "cannot allocate the state";
        al_guard_destroy(g);
        return NULL;
    }
    memset(r->state, 0, st->size);
    if (!guarded(r, g, call_init, "init")) {
        r->status = "init_failed";
    } else if (!guarded(r, g, call_invariants, "invariant")) {
        r->status = "init_failed";
    } else if (r->invariant >= 0) {
        r->status = "init_failed";
        r->phase = "invariant";
    } else {
        if (r->poke) memcpy((unsigned char *)r->state + r->poke_offset, &r->poke_value, sizeof r->poke_value);
        r->status = "running";
        for (r->ticks_run = 0; r->ticks_run < r->ticks; r->ticks_run++) {
            if (!guarded(r, g, call_step, "step")) {
                r->status = "parked";
                break;
            }
        }
    }
    al_guard_destroy(g);
    return NULL;
}

static int run_on_cell_thread(run_t *r)
{
    long page = sysconf(_SC_PAGESIZE);
    if (page <= 0) return EINVAL;
    size_t p = (size_t)page;
    size_t guard = (AL_STACK_FRAME_MAX + p - 1) / p * p;
    size_t total = CELL_STACK + 2 * guard;
    unsigned char *map = mmap(NULL, total, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_STACK, -1, 0);
    if (map == MAP_FAILED) return errno;
    int rc = mprotect(map + guard, CELL_STACK, PROT_READ | PROT_WRITE) ? errno : 0;
    pthread_attr_t attr;
    pthread_t thread;
    if (!rc) rc = pthread_attr_init(&attr);
    if (!rc) {
        rc = pthread_attr_setstack(&attr, map + guard, CELL_STACK);
        if (!rc) rc = pthread_create(&thread, &attr, cell_thread, r);
        pthread_attr_destroy(&attr);
        if (!rc) rc = pthread_join(thread, NULL);
    }
    munmap(map, total);
    return rc;
}

static bool kv_str(al_json_t *j, const char *k, const char *v)
{
    return al_json_key(j, k) && (v ? al_json_string(j, v) : al_json_null(j));
}

static int report(run_t *r)
{
    al_json_t j = {0};
    bool ok = al_json_object_begin(&j) && kv_str(&j, "status", r->status) &&
              al_json_key(&j, "ticks") && al_json_u64(&j, r->ticks_run) && al_json_key(&j, "trap");
    if (ok && r->phase && r->fault.kind != AL_GUARD_OK) {
        const al_trap_site_t *s = r->fault.site < r->d->trap_site_count ? &r->d->trap_sites[r->fault.site] : NULL;
        ok = al_json_object_begin(&j) && kv_str(&j, "code", al_trap_name(r->fault.code)) &&
             kv_str(&j, "phase", r->phase) && al_json_key(&j, "site") &&
             (s ? al_json_u64(&j, r->fault.site) : al_json_null(&j)) && kv_str(&j, "fn", s ? s->fn : NULL) &&
             al_json_key(&j, "line") && al_json_u64(&j, s ? s->line : 0) && al_json_key(&j, "col") &&
             al_json_u64(&j, s ? s->col : 0) && kv_str(&j, "what", s ? s->what : NULL) &&
             al_json_key(&j, "signal") && al_json_bool(&j, r->fault.kind == AL_GUARD_SIGNAL) &&
             al_json_object_end(&j);
    } else if (ok) {
        ok = al_json_null(&j);
    }
    ok = ok && al_json_key(&j, "invariant") && al_json_i64(&j, r->invariant) &&
         al_json_key(&j, "domain_blocks") && al_json_u64(&j, al_domain_count(r->domain)) &&
         al_json_key(&j, "domain_bytes") && al_json_u64(&j, al_domain_bytes(r->domain)) && al_json_key(&j, "state");
    /* The state is encoded separately: an invalid value (an injected enum) is reported as
     * "state": null with "state_valid": false instead of failing the whole report. */
    al_json_t sj = {0};
    bool valid = false;
    if (r->state && strcmp(r->status, "init_failed") != 0) {
        al_reflect_options_t opts = {0, SIZE_MAX, SIZE_MAX};
        al_reflect_page_t page;
        valid = al_reflect_write(r->d->types, r->d->state_type, r->state, &opts, &sj, &page);
    }
    if (ok) ok = valid ? al_json_raw(&j, al_json_data(&sj), al_json_size(&sj)) : al_json_null(&j);
    al_json_destroy(&sj);
    ok = ok && al_json_key(&j, "state_valid") && al_json_bool(&j, valid);
    ok = ok && al_json_object_end(&j);
    if (!ok) {
        fprintf(stderr, "mini_host: cannot encode the result\n");
        al_json_destroy(&j);
        return 3;
    }
    fwrite(al_json_data(&j), 1, al_json_size(&j), stdout);
    fputc('\n', stdout);
    al_json_destroy(&j);
    return 0;
}

static int fail(const char *message, const char *detail)
{
    printf("{\"error\":\"%s\",\"detail\":\"%s\"}\n", message, detail ? detail : "");
    return 2;
}

int main(int argc, char **argv)
{
    run_t r = {.ticks = 1, .dt = 0.016, .invariant = -1};
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        const char *next = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "--ticks") && next) { r.ticks = strtoul(next, NULL, 10); i++; }
        else if (!strcmp(a, "--deadline-ms") && next) { r.deadline_ms = (unsigned)strtoul(next, NULL, 10); i++; }
        else if (!strcmp(a, "--dt") && next) { r.dt = strtod(next, NULL); i++; }
        else if (!strcmp(a, "--mem-limit") && next) { r.mem_limit = strtoul(next, NULL, 10); i++; }
        else if (!strcmp(a, "--poke") && next) {
            char *eq;
            r.poke_offset = strtoul(next, &eq, 10);
            if (*eq != '=') return fail("usage", "--poke OFFSET=U32");
            r.poke_value = (uint32_t)strtoul(eq + 1, NULL, 10);
            r.poke = true;
            i++;
        }
        else if (!strcmp(a, "--wait")) r.wait = true;
        else if (a[0] != '-' && !r.so_path) r.so_path = a;
        else return fail("usage", a);
    }
    if (!r.so_path) return fail("usage", "mini_host CELL.so [--ticks N] [--deadline-ms N] [--dt S] [--poke OFF=V] [--wait]");

    void *dl = dlopen(r.so_path, RTLD_NOW | RTLD_LOCAL);
    if (!dl) return fail("dlopen", dlerror());
    const al_cell_descriptor_t *(*describe)(void);
    *(void **)&describe = dlsym(dl, AL_CELL_DESCRIBE_SYMBOL);
    if (!describe) return fail("dlsym", AL_CELL_DESCRIBE_SYMBOL);
    r.d = describe();
    if (!r.d || r.d->abi_version != AL_RT_ABI_VERSION || r.d->descriptor_size != sizeof(al_cell_descriptor_t))
        return fail("abi", "descriptor mismatch");
    if (r.poke && r.poke_offset + sizeof(uint32_t) > r.d->types[r.d->state_type].size)
        return fail("usage", "--poke outside the state");

    r.imports = calloc(r.d->import_count ? r.d->import_count : 1, sizeof(al_fnptr_t));
    al_platform_error_t perr = {0};
    if (!r.imports || !al_platform_resolve(r.d->imports, r.d->import_count, r.d->caps, r.d->cap_count, r.imports, &perr))
        return fail("imports", perr.code ? perr.code : "allocation");
    if (!(r.domain = al_domain_create(r.mem_limit))) return fail("domain", "allocation");
    r.api = (al_host_api_t){
        .abi_version = AL_RT_ABI_VERSION, .api_size = sizeof(al_host_api_t),
        .trap = al_guard_trap, .safepoint = al_guard_safepoint,
        .arena_init = api_arena_init, .arena_destroy = api_arena_destroy,
        .arena_alloc = api_arena_alloc, .arena_free = api_arena_free,
        .arena_clone_shape = api_arena_clone_shape,
    };
    r.ctx.api = &r.api;
    atomic_init(&r.ctx.poll, 0);
    r.ctx.imports = r.imports;
    r.ctx.host = &r.hctx;
    r.hctx.domain = r.domain;

    if (r.wait) {
        printf("{\"loaded\":true}\n");
        fflush(stdout);
        char line[64];
        if (!fgets(line, sizeof line, stdin)) return fail("wait", "stdin closed");
    }
    int rc = run_on_cell_thread(&r);
    if (rc) return fail("thread", strerror(rc));
    if (r.error) return fail("cell", r.error);
    rc = report(&r);
    al_domain_destroy(r.domain);
    free(r.imports);
    dlclose(dl);
    return rc;
}
