#define _XOPEN_SOURCE 700
#include "agentlang_host.h"
#include "agentlang_platform.h"
#include "agentlang_reflect.h"
#include "fixtures/cell_fixture.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* ---- Harness --------------------------------------------------------------- */

#define FAIL(...) do { fprintf(stderr, "%s:%d: ", __FILE__, __LINE__); \
    fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); abort(); } while (0)
#define CHECK(cond) do { if (!(cond)) FAIL("check failed: %s", #cond); } while (0)
#define EXPECT(r, cond) do { if (!(cond)) FAIL("check failed: %s\nreply: %s", #cond, (r).text); } while (0)

static const char *build_dir;
static char tmp_root[512];
static unsigned dir_counter;

static const char *fx(const char *name)
{
    static char paths[8][1024];
    static unsigned next;
    char *p = paths[next++ % 8];
    snprintf(p, sizeof(paths[0]), "%s/tests/fixtures/%s.so", build_dir, name);
    return p;
}

static void sleep_ms(unsigned ms)
{
    struct timespec t = {(time_t)(ms / 1000), (long)(ms % 1000) * 1000000L};
    while (nanosleep(&t, &t) != 0 && errno == EINTR) {}
}

static char *new_dir(const char *prefix)
{
    char *p = malloc(600);
    CHECK(p);
    snprintf(p, 600, "%s/%s-%u", tmp_root, prefix, ++dir_counter);
    CHECK(mkdir(p, 0700) == 0);
    return p;
}

static size_t dir_entries(const char *dir)
{
    DIR *d = opendir(dir);
    CHECK(d);
    size_t n = 0;
    for (struct dirent *e; (e = readdir(d));)
        if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) n++;
    closedir(d);
    return n;
}

static void copy_bytes(const char *src, const char *dst, bool in_place)
{
    FILE *in = fopen(src, "rb");
    CHECK(in);
    /* In place: truncate and rewrite the same inode, as cp does. */
    int fd = open(dst, O_WRONLY | O_CREAT | O_TRUNC | (in_place ? 0 : O_EXCL), 0600);
    CHECK(fd >= 0);
    char buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), in)) > 0) CHECK(write(fd, buf, n) == (ssize_t)n);
    fclose(in);
    CHECK(close(fd) == 0);
}

/* ---- Event recorder (observers, store, log sink) -------------------------- */

static char events[1024][160];
static size_t nevents;

static void rec(const char *fmt, ...)
{
    if (nevents == sizeof(events) / sizeof(events[0])) FAIL("event log full");
    va_list a;
    va_start(a, fmt);
    vsnprintf(events[nevents++], sizeof(events[0]), fmt, a);
    va_end(a);
}

static long rec_find(const char *prefix, size_t from)
{
    for (size_t i = from; i < nevents; i++)
        if (strncmp(events[i], prefix, strlen(prefix)) == 0) return (long)i;
    return -1;
}

static size_t rec_count(const char *prefix)
{
    size_t n = 0;
    for (long i = rec_find(prefix, 0); i >= 0; i = rec_find(prefix, (size_t)i + 1)) n++;
    return n;
}

static void dump_events(void)
{
    for (size_t i = 0; i < nevents; i++) fprintf(stderr, "  [%zu] %s\n", i, events[i]);
}

static void log_sink(void *user, const char *bytes, size_t len)
{
    (void)user;
    rec("log:%.*s", (int)len, bytes);
}

static void obs_event(void *user, al_host_t *host, const al_host_event_t *ev)
{
    (void)user;
    (void)host;
    switch (ev->kind) {
    case AL_HOST_EV_HISTORY:
        rec("ev:hist:%s:%s:%llu", ev->entry->kind, ev->entry->status, (unsigned long long)ev->entry->gen);
        break;
    case AL_HOST_EV_ACTIVATE: rec("ev:activate:%llu", (unsigned long long)ev->gen); break;
    case AL_HOST_EV_STATUS:
        rec("ev:status:%s", ev->status == AL_HOST_RUNNING ? "running" :
                            ev->status == AL_HOST_PAUSED ? "paused" : "parked");
        break;
    }
}

static bool veto_next;
static bool obs_commit(void *user, al_host_t *host, const al_host_commit_t *c, al_host_error_t *veto)
{
    (void)user;
    (void)host;
    rec("oncommit:%s:%llu", al_host_transition_name(c->transition), (unsigned long long)c->gen);
    if (!veto_next) return true;
    al_host_error_set(veto, "E_STORE_WRITE", "vetoed by the test observer");
    return false;
}

static const al_host_observer_t recorder = {obs_event, obs_commit, NULL};

static al_host_store_outcome_t store_outcome = AL_HOST_STORE_COMMITTED;
static bool reserve_fails;
static al_host_commit_t last_commit;

static bool st_reserve(void *user, al_host_t *host, uint64_t gen, al_host_error_t *err)
{
    (void)user;
    (void)host;
    rec("reserve:%llu", (unsigned long long)gen);
    if (!reserve_fails) return true;
    al_host_error_set(err, "E_STORE_WRITE", "reservation failed (test)");
    return false;
}

static al_host_store_outcome_t st_commit(void *user, al_host_t *host, const al_host_commit_t *c,
                                         al_host_error_t *err)
{
    (void)user;
    (void)host;
    last_commit = *c;
    last_commit.state = NULL;
    rec("store:%s:gen%llu:seq%llu:parent%llu:target%llu:dirty%d:prob%u:grants%u",
        al_host_transition_name(c->transition), (unsigned long long)c->gen,
        (unsigned long long)c->seq, (unsigned long long)c->parent_gen,
        (unsigned long long)c->target_gen, c->dirty_since_parent, c->probation_ticks, c->grant_count);
    CHECK(c->artifact_path && access(c->artifact_path, R_OK) == 0);
    CHECK(c->desc && c->state);
    if (store_outcome == AL_HOST_STORE_VETO) al_host_error_set(err, "E_STORE_WRITE", "pre-append failure (test)");
    return store_outcome;
}

static void st_before_destroy(void *user, al_host_t *host)
{
    (void)user;
    (void)host;
    rec("checkpoint");
}

static bool st_fault_restore(void *user, al_host_t *host)
{
    (void)user;
    (void)host;
    rec("fault_restore");
    return false;
}

static void reset_recorder(void)
{
    nevents = 0;
    veto_next = reserve_fails = false;
    store_outcome = AL_HOST_STORE_COMMITTED;
}

/* ---- Host and request helpers --------------------------------------------- */

typedef struct reply {
    al_json_doc_t doc;
    const al_json_value_t *root;
    char *text;
} reply_t;

static const al_json_value_t *jpath(const al_json_doc_t *doc, const al_json_value_t *v, const char *path)
{
    while (v && *path) {
        if (*path == '[') {
            char *end;
            unsigned long index = strtoul(path + 1, &end, 10);
            CHECK(*end == ']');
            path = end + 1;
            const al_json_value_t *c = al_json_first(v);
            while (c && index--) c = al_json_next(v, c);
            v = c;
        } else {
            size_t n = strcspn(path, ".[");
            v = al_json_get_n(doc, v, path, n);
            path += n;
        }
        if (*path == '.') path++;
    }
    return v;
}

static const al_json_value_t *at(const reply_t *r, const char *path)
{
    return jpath(&r->doc, r->root, path);
}

static const char *str(const reply_t *r, const char *path)
{
    return al_json_get_string(&r->doc, at(r, path), NULL);
}

static bool is_str(const reply_t *r, const char *path, const char *want)
{
    const char *s = str(r, path);
    return s && strcmp(s, want) == 0;
}

static int64_t num(const reply_t *r, const char *path)
{
    int64_t v;
    if (!al_json_get_i64(at(r, path), &v)) FAIL("%s is not an integer in %s", path, r->text);
    return v;
}

static double real(const reply_t *r, const char *path)
{
    double v;
    if (!al_json_get_f64(at(r, path), &v)) FAIL("%s is not a number in %s", path, r->text);
    return v;
}

static bool flag(const reply_t *r, const char *path)
{
    bool v;
    if (!al_json_get_bool(at(r, path), &v)) FAIL("%s is not a boolean in %s", path, r->text);
    return v;
}

static bool is_null(const reply_t *r, const char *path)
{
    return al_json_kind(at(r, path)) == AL_JSON_NULL;
}

static size_t count(const reply_t *r, const char *path)
{
    const al_json_value_t *v = at(r, path);
    size_t n = 0;
    for (const al_json_value_t *c = al_json_first(v); c; c = al_json_next(v, c)) n++;
    return n;
}

static void drop(reply_t *r)
{
    al_json_doc_destroy(&r->doc);
    free(r->text);
}

static reply_t raw(al_host_t *h, const char *request)
{
    al_json_doc_t req = {0};
    CHECK(al_json_parse(&req, request, strlen(request), NULL));
    al_json_t out = {0};
    al_host_request(h, &req, al_json_root(&req), &out);
    al_json_doc_destroy(&req);
    reply_t r = {0};
    CHECK(al_json_data(&out));
    r.text = strdup(al_json_data(&out));
    CHECK(r.text && al_json_parse(&r.doc, r.text, strlen(r.text), NULL));
    al_json_destroy(&out);
    r.root = al_json_root(&r.doc);
    CHECK(num(&r, "v") == 1);
    return r;
}

static reply_t call(al_host_t *h, const char *method, const char *fmt, ...)
{
    char params[4096], request[4400];
    va_list a;
    va_start(a, fmt);
    vsnprintf(params, sizeof(params), fmt ? fmt : "{}", a);
    va_end(a);
    snprintf(request, sizeof(request), "{\"v\":1,\"id\":\"t\",\"method\":\"%s\",\"params\":%s}", method, params);
    return raw(h, request);
}

static bool ok(const reply_t *r)
{
    return flag(r, "ok");
}

static void expect_ok(const reply_t *r)
{
    EXPECT(*r, ok(r));
}

static void expect_error(const reply_t *r, const char *code)
{
    EXPECT(*r, !ok(r) && is_str(r, "error.code", code));
}

static void call_ok(al_host_t *h, const char *method, const char *params)
{
    reply_t r = call(h, method, params);
    expect_ok(&r);
    drop(&r);
}

static reply_t patch_at(al_host_t *h, const char *path, const char *ir, const char *base, const char *extra)
{
    return call(h, "patch", "{\"so_path\":\"%s\",\"ir_hash\":\"%s\",\"base_ir_hash\":\"%s\"%s%s}", path,
                ir, base, extra ? "," : "", extra ? extra : "");
}

static reply_t patch(al_host_t *h, const char *fixture, const char *ir, const char *base, const char *extra)
{
    return patch_at(h, fx(fixture), ir, base, extra);
}

static void patch_ok(al_host_t *h, const char *fixture, const char *ir, const char *base, const char *extra)
{
    reply_t r = patch(h, fixture, ir, base, extra);
    expect_ok(&r);
    drop(&r);
}

static int64_t state_i64(al_host_t *h, const char *path)
{
    reply_t r = call(h, "state", "{\"path\":\"%s\"}", path);
    expect_ok(&r);
    int64_t v = num(&r, "result.value");
    drop(&r);
    return v;
}

static double state_f64(al_host_t *h, const char *path)
{
    reply_t r = call(h, "state", "{\"path\":\"%s\"}", path);
    expect_ok(&r);
    double v = real(&r, "result.value");
    drop(&r);
    return v;
}

static char *state_text(al_host_t *h)
{
    reply_t r = call(h, "state", NULL);
    expect_ok(&r);
    char *text = strdup(r.text);
    drop(&r);
    return text;
}

static reply_t inspect(al_host_t *h)
{
    reply_t r = call(h, "inspect", "{\"brief\":true}");
    expect_ok(&r);
    return r;
}

static const char *last_history(al_host_t *h, char *buf, size_t cap)
{
    reply_t r = call(h, "history", NULL);
    expect_ok(&r);
    size_t n = count(&r, "result.entries");
    char path[64];
    snprintf(path, sizeof(path), "result.entries[%zu]", n - 1);
    const al_json_value_t *e = at(&r, path);
    char gen[24] = "null";
    int64_t g;
    if (al_json_get_i64(jpath(&r.doc, e, "gen"), &g)) snprintf(gen, sizeof(gen), "%lld", (long long)g);
    const char *error = al_json_get_string(&r.doc, jpath(&r.doc, e, "error"), NULL);
    snprintf(buf, cap, "%s:%s:%s:%s", al_json_get_string(&r.doc, jpath(&r.doc, e, "kind"), NULL),
             al_json_get_string(&r.doc, jpath(&r.doc, e, "status"), NULL), gen, error ? error : "-");
    drop(&r);
    return buf;
}

#define EXPECT_LAST(h, want) do { char b_[256]; const char *g_ = last_history((h), b_, sizeof(b_)); \
    if (strcmp(g_, (want)) != 0) FAIL("last history entry %s, expected %s", g_, (want)); } while (0)

typedef struct live_host {
    al_host_t *h;
    char *gen_dir;
} live_host_t;

static void config(al_host_config_t *cfg)
{
    al_host_config_init(cfg);
    cfg->tick_ms = 16;
}

static live_host_t start_at(al_host_config_t *cfg, const char *so_path)
{
    live_host_t l = {NULL, new_dir("gen")};
    cfg->so_path = so_path;
    cfg->gen_dir = l.gen_dir;
    al_json_t err = {0};
    l.h = al_host_create(cfg, &err);
    if (!l.h) FAIL("al_host_create failed: %s", al_json_data(&err) ? al_json_data(&err) : "?");
    al_json_destroy(&err);
    return l;
}

static live_host_t start(al_host_config_t *cfg, const char *fixture)
{
    return start_at(cfg, fx(fixture));
}

static live_host_t start_default(const char *fixture)
{
    al_host_config_t cfg;
    config(&cfg);
    return start(&cfg, fixture);
}

static void stop(live_host_t *l)
{
    al_host_destroy(l->h);
    /* Every private copy is unlinked when its image is unloaded. */
    CHECK(dir_entries(l->gen_dir) == 0);
    CHECK(rmdir(l->gen_dir) == 0);
    free(l->gen_dir);
}

static void ticks(al_host_t *h, unsigned n)
{
    while (n--) al_host_tick(h);
}

static reply_t create_fails(al_host_config_t *cfg, const char *fixture)
{
    char *dir = new_dir("gen");
    cfg->so_path = fixture ? fx(fixture) : "/nonexistent/cell.so";
    if (!cfg->gen_dir) cfg->gen_dir = dir;
    al_json_t err = {0};
    CHECK(al_host_create(cfg, &err) == NULL);
    reply_t r = {0};
    CHECK(al_json_data(&err));
    r.text = strdup(al_json_data(&err));
    CHECK(al_json_parse(&r.doc, r.text, strlen(r.text), NULL));
    r.root = al_json_root(&r.doc);
    al_json_destroy(&err);
    CHECK(dir_entries(dir) == 0 && rmdir(dir) == 0);
    free(dir);
    return r;
}

/* ---- 1. Start, ticks, inspect, source, state, pause/tick/resume ------------ */

static void test_basics(void)
{
    live_host_t l = start_default("cell_flock_v1");
    al_host_t *h = l.h;
    CHECK(strcmp(al_host_cell_name(h), "flock") == 0);
    CHECK(al_host_step_started_ns(h) == 0 && !al_host_should_exit(h, NULL));
    ticks(h, 3);

    reply_t r = call(h, "inspect", NULL);
    expect_ok(&r);
    EXPECT(r, is_str(&r, "id", "t") && is_str(&r, "result.status", "running"));
    EXPECT(r, num(&r, "result.generation") == 1 && num(&r, "result.tick") == 3);
    EXPECT(r, is_str(&r, "result.ir_hash", IR_F1) && is_str(&r, "result.state_type_hash", HS_FLOCK1));
    EXPECT(r, is_str(&r, "result.state_type", "FlockState") && is_null(&r, "result.base_ir_hash"));
    EXPECT(r, num(&r, "result.memory.live.blocks") == 3 && num(&r, "result.memory.live.bytes") > 0);
    EXPECT(r, count(&r, "result.memory.snapshots") == 0 && !flag(&r, "result.tainted"));
    EXPECT(r, at(&r, "result.restart_advice") && is_null(&r, "result.restart_advice"));
    EXPECT(r, num(&r, "result.timing.steps") == 3 && num(&r, "result.timing.max_step_ns") > 0);
    EXPECT(r, is_str(&r, "result.timing.dt", "nominal") && is_null(&r, "result.last_fault"));
    EXPECT(r, num(&r, "result.history.entries") == 1 && count(&r, "result.caps.declared") == 0);
    EXPECT(r, is_str(&r, "result.invariants[0]", "state.count >= 0"));
    EXPECT(r, is_str(&r, "result.manifest.cell_name", "flock"));
    drop(&r);
    r = inspect(h);
    EXPECT(r, at(&r, "result.manifest") == NULL);
    drop(&r);

    r = call(h, "source", NULL);
    expect_ok(&r);
    EXPECT(r, is_str(&r, "result.format", "al") && strstr(str(&r, "result.text"), "cell flock"));
    EXPECT(r, is_str(&r, "result.ir_hash", IR_F1));
    drop(&r);
    r = call(h, "source", "{\"format\":\"ir\"}");
    EXPECT(r, ok(&r) && strstr(str(&r, "result.text"), IR_F1));
    drop(&r);
    r = call(h, "source", "{\"format\":\"c\"}");
    expect_error(&r, "E_BAD_REQUEST");
    drop(&r);

    /* state: root, paths, pagination, depth, errors */
    r = call(h, "state", NULL);
    expect_ok(&r);
    EXPECT(r, is_str(&r, "result.type", "FlockState") && is_str(&r, "result.type_hash", HS_FLOCK1));
    EXPECT(r, num(&r, "result.value.count") == 3 && num(&r, "result.value.items.len") == 5);
    EXPECT(r, num(&r, "result.value.items.slots") == 6 && !flag(&r, "result.truncated"));
    EXPECT(r, num(&r, "result.value.focus.index") == 2 && num(&r, "result.value.focus.gen") == 1);
    drop(&r);
    r = call(h, "state", "{\"path\":\"items\",\"offset\":1,\"limit\":2}");
    expect_ok(&r);
    EXPECT(r, flag(&r, "result.truncated") && num(&r, "result.total") == 5);
    EXPECT(r, count(&r, "result.value.items") == 2 && num(&r, "result.value.items[0].handle.index") == 2);
    EXPECT(r, num(&r, "result.value.items[0].value.x") == 6 && is_str(&r, "result.type", "Arena<Point>"));
    drop(&r);
    CHECK(state_i64(h, "items[2].x") == 6 && state_i64(h, "focus.index") == 2);
    r = call(h, "state", "{\"path\":\"items[2].x\"}");
    EXPECT(r, ok(&r) && is_str(&r, "result.type", "i64") && is_str(&r, "result.type_hash", HASH_I64));
    drop(&r);
    r = call(h, "state", "{\"depth\":1}");
    EXPECT(r, ok(&r) && is_null(&r, "result.value.items") && flag(&r, "result.truncated"));
    drop(&r);
    r = call(h, "state", "{\"path\":\"nope\"}");
    expect_error(&r, "E_PATH_INVALID");
    EXPECT(r, is_str(&r, "error.details.segment", "nope") && count(&r, "error.details.fields") == 3);
    drop(&r);
    r = call(h, "state", "{\"path\":\"items[1]\"}");
    expect_error(&r, "E_PATH_INVALID");
    drop(&r);
    r = call(h, "state", "{\"limit\":\"x\"}");
    expect_error(&r, "E_BAD_REQUEST");
    EXPECT(r, is_str(&r, "error.details.param", "limit"));
    drop(&r);

    /* pause, tick 3, resume */
    r = call(h, "pause", NULL);
    EXPECT(r, ok(&r) && is_str(&r, "result.status", "paused") && num(&r, "result.tick") == 3);
    drop(&r);
    ticks(h, 2);
    CHECK(al_host_tick_count(h) == 3);
    r = call(h, "tick", "{\"count\":3}");
    EXPECT(r, ok(&r) && num(&r, "result.ticks_run") == 3 && num(&r, "result.tick") == 6);
    EXPECT(r, is_str(&r, "result.status", "paused"));
    drop(&r);
    r = call(h, "resume", NULL);
    EXPECT(r, ok(&r) && is_str(&r, "result.status", "running"));
    drop(&r);
    r = call(h, "tick", NULL);
    expect_error(&r, "E_NOT_PAUSED");
    drop(&r);
    r = call(h, "resume", NULL);
    expect_error(&r, "E_NOT_PARKED");
    drop(&r);

    /* envelope errors */
    r = raw(h, "{\"v\":1,\"id\":7,\"method\":\"frobnicate\"}");
    expect_error(&r, "E_UNKNOWN_METHOD");
    EXPECT(r, num(&r, "id") == 7);
    drop(&r);
    r = raw(h, "{\"v\":1,\"id\":8}");
    expect_error(&r, "E_BAD_REQUEST");
    drop(&r);
    r = raw(h, "{\"v\":1,\"method\":\"inspect\",\"params\":[1]}");
    EXPECT(r, !ok(&r) && is_null(&r, "id"));
    drop(&r);
    r = raw(h, "[]");
    expect_error(&r, "E_BAD_REQUEST");
    drop(&r);

    /* a tick that traps: E_STEP_TRAP, the cell parks */
    patch_ok(h, "cell_flock_leak", IR_F7, IR_F1, "\"probation_ticks\":0");
    call_ok(h, "pause", NULL);
    r = call(h, "tick", "{\"count\":2}");
    expect_error(&r, "E_STEP_TRAP");
    EXPECT(r, is_str(&r, "error.details.fault.trap", "TRAP_INDEX_OOB") && num(&r, "error.details.ticks_run") == 0);
    EXPECT(r, is_str(&r, "error.details.fault.function", "flock.step"));
    drop(&r);
    r = inspect(h);
    EXPECT(r, is_str(&r, "result.status", "parked") && is_str(&r, "result.last_fault.phase", "step"));
    drop(&r);
    stop(&l);
}

/* ---- 2. Code-only and migrating swaps --------------------------------------- */

static void test_swaps(void)
{
    live_host_t l = start_default("cell_counter_v1");
    al_host_t *h = l.h;
    ticks(h, 5);
    reply_t r = patch(h, "cell_counter_v2", IR_C2, IR_C1, "\"note\":\"double\"");
    expect_ok(&r);
    EXPECT(r, num(&r, "result.old_gen") == 1 && num(&r, "result.new_gen") == 2);
    EXPECT(r, !flag(&r, "result.migrated") && num(&r, "result.probation_ticks") == 1);
    drop(&r);
    CHECK(state_i64(h, "count") == 7 && al_host_tick_count(h) == 6); /* one probation step of v2 */
    ticks(h, 1);
    CHECK(state_i64(h, "count") == 9);
    r = inspect(h);
    EXPECT(r, is_str(&r, "result.ir_hash", IR_C2) && is_str(&r, "result.base_ir_hash", IR_C1));
    EXPECT(r, count(&r, "result.memory.snapshots") == 1 && num(&r, "result.memory.snapshots[0].gen") == 1);
    EXPECT(r, num(&r, "result.memory.snapshots[0].tick") == 5);
    drop(&r);
    stop(&l);

    l = start_default("cell_flock_v1");
    h = l.h;
    ticks(h, 2);
    r = patch(h, "cell_flock_v2", IR_F2, IR_F1, NULL);
    expect_ok(&r);
    EXPECT(r, flag(&r, "result.migrated") && num(&r, "result.new_gen") == 2);
    drop(&r);
    r = call(h, "state", NULL);
    expect_ok(&r);
    EXPECT(r, is_str(&r, "result.type_hash", HS_FLOCK2));
    /* Slot indices, generations and the free list survive; total = 3+5+6+7+8. */
    EXPECT(r, num(&r, "result.value.items.len") == 5 && num(&r, "result.value.items.slots") == 6);
    EXPECT(r, num(&r, "result.value.total") == 29 && num(&r, "result.value.count") == 3);
    EXPECT(r, num(&r, "result.value.focus.index") == 2 && num(&r, "result.value.focus.gen") == 1);
    drop(&r);
    CHECK(state_i64(h, "items[2].x") == 6 && state_i64(h, "items[2].y") == 51);
    r = call(h, "state", "{\"path\":\"items[1]\"}");
    expect_error(&r, "E_PATH_INVALID");
    drop(&r);
    /* The handle stored in state is still valid in the migrated arena. */
    const al_cell_descriptor_t *d = al_host_active_descriptor(h);
    const unsigned char *s = al_host_live_state(h);
    al_handle_t focus;
    memcpy(&focus, s + d->types[d->state_type].fields[1].offset, sizeof(focus));
    CHECK(al_arena_live((const al_arena_t *)s, focus));
    r = inspect(h);
    EXPECT(r, num(&r, "result.memory.snapshots[0].gen") == 1 && is_str(&r, "result.state_type_hash", HS_FLOCK2));
    drop(&r);
    stop(&l);
}

/* ---- 3. Gates reject before touching state ---------------------------------- */

typedef struct gate_case {
    const char *fixture, *ir, *base, *extra, *code;
} gate_case_t;

static void expect_untouched(al_host_t *h, const char *before, uint64_t gen, uint32_t grants)
{
    char *now = state_text(h);
    CHECK(strcmp(before, now) == 0);
    free(now);
    reply_t r = inspect(h);
    EXPECT(r, num(&r, "result.generation") == (int64_t)gen && is_str(&r, "result.status", "running"));
    EXPECT(r, count(&r, "result.caps.granted") == grants);
    drop(&r);
}

static void test_gates(void)
{
    reset_recorder();
    al_host_config_t cfg;
    config(&cfg);
    cfg.grants_set = true; /* grant nothing */
    al_host_config_add_observer(&cfg, &recorder);
    live_host_t l = start(&cfg, "cell_counter_v1");
    al_host_t *h = l.h;
    ticks(h, 2);
    char *before = state_text(h);
    const gate_case_t cases[] = {
        {"cell_nosymbol", IR_C2, IR_C1, NULL, "E_LOAD_FAILED"},
        {"cell_missing_file", IR_C2, IR_C1, NULL, "E_LOAD_FAILED"},
        {"cell_counter_badabi", IR_CA, IR_C1, NULL, "E_ABI_MISMATCH"},
        {"cell_counter_badsize", IR_CZ, IR_C1, NULL, "E_ABI_MISMATCH"},
        {"cell_counter_other", IR_CO, IR_C1, NULL, "E_CELL_MISMATCH"},
        {"cell_counter_v2", IR_C3, IR_C1, NULL, "E_BUNDLE_MISMATCH"},
        {"cell_counter_v2", IR_C2, IR_C3, NULL, "E_PATCH_STALE_BASE"},
        {"cell_counter_stale", IR_C4, IR_C1, NULL, "E_PATCH_STALE_BASE"},
        {"cell_counter_nobase", IR_C8, IR_C1, NULL, "E_PATCH_STALE_BASE"},
        {"cell_counter_wide", IR_C5, IR_C1, NULL, "E_STATE_HASH_MISMATCH"},
        {"cell_counter_migfrom", IR_C7, IR_C1, NULL, "E_STATE_HASH_MISMATCH"},
        /* A same-schema repair with a wrong source hash: its migrate traps if invoked. */
        {"cell_counter_repair_badhash", IR_C1, IR_C1, NULL, "E_STATE_HASH_MISMATCH"},
        {"cell_counter_noimport", IR_CX, IR_C1, NULL, "E_IMPORT_UNAVAILABLE"},
        {"cell_counter_clock", IR_CK, IR_C1, NULL, "E_CAP_NOT_GRANTED"},
        {"cell_counter_clockcap", IR_CK2, IR_C1, NULL, "E_CAP_NOT_GRANTED"},
        {"cell_counter_v2", IR_C2, IR_C1, "\"snapshot\":\"none\"", "E_BAD_REQUEST"},
        {"cell_counter_invtrap", IR_C6, IR_C1, NULL, "E_INVARIANT_VIOLATION"},
    };
    size_t entries = 1;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        const gate_case_t *c = &cases[i];
        reply_t r = patch(h, c->fixture, c->ir, c->base, c->extra);
        expect_error(&r, c->code);
        EXPECT(r, !flag(&r, "error.details.rolled_back"));
        if (strcmp(c->fixture, "cell_counter_clock") == 0 || strcmp(c->fixture, "cell_counter_clockcap") == 0)
            EXPECT(r, is_str(&r, "error.details.cap", "clock"));
        if (strcmp(c->fixture, "cell_counter_invtrap") == 0) {
            EXPECT(r, is_str(&r, "error.details.fault.trap", "TRAP_DIV_ZERO"));
            EXPECT(r, is_str(&r, "error.details.fault.kind", "invariant"));
            EXPECT(r, is_str(&r, "error.details.fault.invariant", "100 / (state.step_size - 1) > 0"));
        }
        if (strcmp(c->code, "E_STATE_HASH_MISMATCH") == 0)
            EXPECT(r, is_str(&r, "error.details.active_state_type_hash", HS_COUNTER));
        drop(&r);
        char want[128];
        snprintf(want, sizeof(want), "patch:rejected:null:%s", c->code);
        EXPECT_LAST(h, want);
        entries++;
        expect_untouched(h, before, 1, 0);
    }
    CHECK(rec_count("ev:activate") == 0 && rec_count("oncommit:patch") == 0);
    CHECK(al_host_images_loaded(h) == 1 && dir_entries(l.gen_dir) == 1);
    reply_t r = call(h, "history", NULL);
    EXPECT(r, count(&r, "result.entries") == entries);
    drop(&r);

    /* Requests refused before loading are not attempts. */
    r = patch(h, "cell_counter_v2", IR_C2, IR_C1, "\"grant\":[\"network\"]");
    expect_error(&r, "E_BAD_REQUEST");
    drop(&r);
    r = call(h, "patch", "{\"so_path\":\"x\"}");
    expect_error(&r, "E_BAD_REQUEST");
    drop(&r);

    /* Repair one field and retry: the same artifact with the capability granted. */
    r = patch(h, "cell_counter_clock", IR_CK, IR_C1, "\"grant\":[\"clock\"],\"probation_ticks\":0");
    expect_ok(&r);
    EXPECT(r, num(&r, "result.new_gen") == 2);
    drop(&r);
    r = inspect(h);
    EXPECT(r, is_str(&r, "result.caps.granted[0]", "clock") && is_str(&r, "result.ir_hash", IR_CK));
    drop(&r);
    r = call(h, "history", NULL);
    EXPECT(r, is_str(&r, "result.entries[18].grant[0]", "clock") && num(&r, "result.entries[18].gen") == 2);
    drop(&r);
    free(before);
    stop(&l);

    /* Declared-only capability, then the same retry. */
    l = start(&cfg, "cell_counter_v1");
    r = patch(l.h, "cell_counter_clockcap", IR_CK2, IR_C1, "\"grant\":[\"clock\"]");
    expect_ok(&r);
    drop(&r);
    stop(&l);
}

/* ---- 4. Migration failures leave the old generation running ---------------- */

static void test_migration_failures(void)
{
    live_host_t l = start_default("cell_flock_v1");
    al_host_t *h = l.h;
    ticks(h, 2);
    char *before = state_text(h);
    reply_t r = patch(h, "cell_flock_migtrap", IR_F3, IR_F1, NULL);
    expect_error(&r, "E_MIGRATION_TRAP");
    EXPECT(r, !flag(&r, "error.details.rolled_back") && is_str(&r, "error.details.fault.trap", "TRAP_UNWRAP_NONE"));
    EXPECT(r, is_str(&r, "error.details.fault.function", "migrate FlockState"));
    EXPECT(r, is_str(&r, "error.details.fault.expr", "unwrap(None)") && num(&r, "error.details.fault.line") == 34);
    drop(&r);
    expect_untouched(h, before, 1, 0);
    r = patch(h, "cell_flock_migslow", IR_F4, IR_F1, "\"deadline_ms\":30");
    expect_error(&r, "E_MIGRATION_TIMEOUT");
    EXPECT(r, is_str(&r, "error.details.fault.trap", "TRAP_DEADLINE") && !flag(&r, "error.details.rolled_back"));
    drop(&r);
    expect_untouched(h, before, 1, 0);
    r = patch(h, "cell_flock_miginv", IR_F5, IR_F1, NULL);
    expect_error(&r, "E_INVARIANT_VIOLATION");
    EXPECT(r, is_str(&r, "error.details.fault.invariant", "state.total >= 0"));
    EXPECT(r, num(&r, "error.details.fault.invariant_index") == 1 && !flag(&r, "error.details.rolled_back"));
    drop(&r);
    expect_untouched(h, before, 1, 0);
    CHECK(al_domain_count(al_host_live_domain(h)) == 3 && al_host_images_loaded(h) == 1);
    EXPECT_LAST(h, "patch:rejected:null:E_INVARIANT_VIOLATION");
    ticks(h, 1);
    CHECK(state_i64(h, "count") == 3);
    free(before);
    stop(&l);
}

/* ---- 5. Probation failures roll back ---------------------------------------- */

static void test_probation(void)
{
    live_host_t l = start_default("cell_flock_v1");
    al_host_t *h = l.h;
    ticks(h, 2);
    char *before = state_text(h);
    const struct { const char *fixture, *ir, *extra, *code, *trap; } cases[] = {
        {"cell_flock_ptrap", IR_FA, NULL, "E_PROBATION_TRAP", "TRAP_ASSERT"},
        {"cell_flock_pspin", IR_FB, "\"deadline_ms\":30", "E_PROBATION_TIMEOUT", "TRAP_DEADLINE"},
        {"cell_flock_neg", IR_F9, NULL, "E_INVARIANT_VIOLATION", NULL},
        {"cell_flock_v2trap", IR_FC, "\"probation_ticks\":2", "E_PROBATION_TRAP", "TRAP_ASSERT"},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        reply_t r = patch(h, cases[i].fixture, cases[i].ir, IR_F1, cases[i].extra);
        expect_error(&r, cases[i].code);
        EXPECT(r, flag(&r, "error.details.rolled_back") && is_str(&r, "error.details.fault.phase", "probation"));
        if (cases[i].trap) EXPECT(r, is_str(&r, "error.details.fault.trap", cases[i].trap));
        else EXPECT(r, is_str(&r, "error.details.fault.invariant", "state.count >= 0"));
        drop(&r);
        char want[128];
        snprintf(want, sizeof(want), "patch:rolled_back:%zu:%s", i + 2, cases[i].code);
        EXPECT_LAST(h, want);
        expect_untouched(h, before, 1, 0);
        CHECK(al_host_tick_count(h) == 2 && al_domain_count(al_host_live_domain(h)) == 3);
        CHECK(al_host_images_loaded(h) == 1);
    }
    reply_t r = inspect(h);
    EXPECT(r, count(&r, "result.memory.snapshots") == 0 && is_str(&r, "result.state_type_hash", HS_FLOCK1));
    drop(&r);
    /* Failed attempts keep their numbers. */
    r = patch(h, "cell_flock_v2", IR_F2, IR_F1, NULL);
    EXPECT(r, ok(&r) && num(&r, "result.new_gen") == 6 && num(&r, "result.old_gen") == 1);
    drop(&r);
    free(before);
    stop(&l);

    /* An immediate log line from a failed probation step stays published. */
    nevents = 0;
    l = start_default("cell_counter_log");
    r = patch(l.h, "cell_counter_logtrap", IR_CL2, IR_CL, NULL);
    expect_error(&r, "E_PROBATION_TRAP");
    drop(&r);
    CHECK(rec_count("log:probation-log") == 1);
    stop(&l);
}

/* ---- 6. Snapshot none --------------------------------------------------------- */

static void test_snapshot_none(void)
{
    live_host_t l = start_default("cell_counter_v1");
    al_host_t *h = l.h;
    ticks(h, 4);
    reply_t r = patch(h, "cell_counter_v2", IR_C2, IR_C1, "\"snapshot\":\"none\",\"probation_ticks\":1");
    expect_error(&r, "E_BAD_REQUEST");
    EXPECT(r, !flag(&r, "error.details.rolled_back"));
    drop(&r);
    CHECK(al_host_generation(h) == 1 && state_i64(h, "count") == 4);
    r = patch(h, "cell_counter_v2", IR_C2, IR_C1, "\"snapshot\":\"none\",\"probation_ticks\":0");
    EXPECT(r, ok(&r) && num(&r, "result.new_gen") == 2 && num(&r, "result.probation_ticks") == 0);
    drop(&r);
    CHECK(state_i64(h, "count") == 4 && al_host_tick_count(h) == 4);
    r = inspect(h);
    EXPECT(r, count(&r, "result.memory.snapshots") == 0 && !flag(&r, "result.history.ring[0].snapshot"));
    drop(&r);
    ticks(h, 1);
    CHECK(state_i64(h, "count") == 6);
    stop(&l);
}

/* ---- 7. Parking --------------------------------------------------------------- */

static bool clone_with_count(al_host_t *h, int64_t value)
{
    const al_cell_descriptor_t *d = al_host_active_descriptor(h);
    const al_type_desc_t *t = &d->types[d->state_type];
    al_domain_t *domain = al_domain_create(0);
    void *state = al_domain_alloc(domain, t->size, t->align);
    CHECK(domain && state && al_reflect_clone(d->types, d->state_type, al_host_live_state(h), state, domain));
    for (uint32_t i = 0; i < t->count; i++)
        if (strcmp(t->fields[i].name, "count") == 0)
            memcpy((unsigned char *)state + t->fields[i].offset, &value, sizeof(value));
    al_host_error_t err;
    al_host_error_init(&err);
    return al_host_replace_state(h, state, domain, &err);
}

static void test_park(void)
{
    reset_recorder();
    al_host_config_t cfg;
    config(&cfg);
    al_host_config_add_observer(&cfg, &recorder);
    live_host_t l = start(&cfg, "cell_flock_v1");
    al_host_t *h = l.h;
    ticks(h, 1);
    patch_ok(h, "cell_flock_leak", IR_F7, IR_F1, "\"probation_ticks\":0");
    size_t blocks = al_domain_count(al_host_live_domain(h));
    size_t bytes = al_domain_bytes(al_host_live_domain(h));
    CHECK(blocks == 3);
    ticks(h, 1);
    /* The step's local arena is reclaimed; the state is left as the trap found it. */
    CHECK(al_domain_count(al_host_live_domain(h)) == blocks && al_domain_bytes(al_host_live_domain(h)) == bytes);
    CHECK(al_host_status(h) == AL_HOST_PARKED && rec_count("ev:status:parked") == 1);
    reply_t r = inspect(h);
    EXPECT(r, is_str(&r, "result.status", "parked") && is_str(&r, "result.last_fault.kind", "trap"));
    EXPECT(r, is_str(&r, "result.last_fault.trap", "TRAP_INDEX_OOB"));
    EXPECT(r, is_str(&r, "result.last_fault.function", "flock.step"));
    EXPECT(r, num(&r, "result.last_fault.line") == 23 && num(&r, "result.last_fault.column") == 13);
    EXPECT(r, is_str(&r, "result.last_fault.expr", "probe[9]") && num(&r, "result.last_fault.gen") == 2);
    EXPECT(r, num(&r, "result.last_fault.tick") == 1 && !flag(&r, "result.last_fault.tainted"));
    drop(&r);
    CHECK(state_i64(h, "count") == 2);
    ticks(h, 3);
    CHECK(al_host_tick_count(h) == 1 && state_i64(h, "count") == 2);
    r = patch(h, "cell_flock_fixed", IR_F8, IR_F7, NULL);
    expect_ok(&r);
    drop(&r);
    CHECK(al_host_status(h) == AL_HOST_RUNNING); /* a successful patch resumes */
    CHECK(state_i64(h, "count") == 12 && rec_count("ev:status:running") == 1);
    ticks(h, 1);
    CHECK(state_i64(h, "count") == 22);
    stop(&l);

    /* resume refuses while invariants fail and works after a repair */
    config(&cfg);
    cfg.check_invariants = 1;
    l = start(&cfg, "cell_flock_v1");
    h = l.h;
    patch_ok(h, "cell_flock_neg", IR_F9, IR_F1, "\"probation_ticks\":0");
    ticks(h, 1);
    r = inspect(h);
    EXPECT(r, is_str(&r, "result.status", "parked") && is_str(&r, "result.last_fault.kind", "invariant"));
    EXPECT(r, is_str(&r, "result.last_fault.invariant", "state.count >= 0"));
    drop(&r);
    r = call(h, "resume", NULL);
    expect_error(&r, "E_INVARIANT_VIOLATION");
    EXPECT(r, is_str(&r, "error.details.fault.phase", "resume"));
    drop(&r);
    CHECK(al_host_status(h) == AL_HOST_PARKED);
    CHECK(clone_with_count(h, 5) && al_host_dirty_since_parent(h));
    r = call(h, "resume", NULL);
    EXPECT(r, ok(&r) && is_str(&r, "result.status", "running"));
    drop(&r);
    CHECK(state_i64(h, "count") == 5);
    stop(&l);
}

/* ---- 8. On-fault policies ---------------------------------------------------- */

static void test_on_fault(void)
{
    al_host_config_t cfg;
    config(&cfg);
    cfg.on_fault = AL_ON_FAULT_EXIT;
    live_host_t l = start(&cfg, "cell_flock_v1");
    patch_ok(l.h, "cell_flock_leak", IR_F7, IR_F1, "\"probation_ticks\":0");
    int status = -1;
    CHECK(!al_host_should_exit(l.h, &status));
    ticks(l.h, 1);
    CHECK(al_host_should_exit(l.h, &status) && status == AL_HOST_EXIT_FAULT);
    CHECK(al_host_status(l.h) == AL_HOST_PARKED);
    stop(&l);

    reset_recorder();
    config(&cfg);
    cfg.on_fault = AL_ON_FAULT_RESTORE;
    cfg.store.fault_restore = st_fault_restore;
    al_host_config_add_observer(&cfg, &recorder);
    l = start(&cfg, "cell_flock_v1");
    al_host_t *h = l.h;
    ticks(h, 2);
    patch_ok(h, "cell_flock_leak", IR_F7, IR_F1, "\"probation_ticks\":0");
    ticks(h, 1);
    reply_t r = inspect(h);
    EXPECT(r, is_str(&r, "result.status", "running") && num(&r, "result.generation") == 3);
    EXPECT(r, is_str(&r, "result.ir_hash", IR_F1) && num(&r, "result.tick") == 2);
    EXPECT(r, is_str(&r, "result.last_fault.trap", "TRAP_INDEX_OOB"));
    /* The faulted state is not kept as a snapshot; the restored one stays retained. */
    EXPECT(r, count(&r, "result.memory.snapshots") == 1 && num(&r, "result.memory.snapshots[0].gen") == 1);
    drop(&r);
    CHECK(state_i64(h, "count") == 2 && rec_count("fault_restore") == 0);
    EXPECT_LAST(h, "rollback:active:3:-");
    r = call(h, "history", NULL);
    EXPECT(r, is_str(&r, "result.entries[2].note", "on-fault restore"));
    EXPECT(r, is_str(&r, "result.entries[2].mode", "snapshot") && num(&r, "result.entries[2].target_gen") == 1);
    drop(&r);
    ticks(h, 1);
    CHECK(state_i64(h, "count") == 3);
    stop(&l);

    /* Without a retained snapshot: the store fallback, then park. */
    nevents = 0;
    l = start(&cfg, "cell_flock_v1");
    patch_ok(l.h, "cell_flock_leak", IR_F7, IR_F1, "\"probation_ticks\":0,\"snapshot\":\"none\"");
    ticks(l.h, 1);
    CHECK(al_host_status(l.h) == AL_HOST_PARKED && rec_count("fault_restore") == 1);
    stop(&l);
}

/* ---- 9. Rollback ------------------------------------------------------------- */

static void test_rollback(void)
{
    live_host_t l = start_default("cell_counter_v1");
    al_host_t *h = l.h;
    ticks(h, 3);
    patch_ok(h, "cell_counter_v2", IR_C2, IR_C1, "\"probation_ticks\":0");
    ticks(h, 2);
    CHECK(state_i64(h, "count") == 7 && al_host_tick_count(h) == 5);

    reply_t r = call(h, "rollback", NULL); /* code mode: the current state continues */
    expect_ok(&r);
    EXPECT(r, num(&r, "result.old_gen") == 2 && num(&r, "result.new_gen") == 3);
    EXPECT(r, num(&r, "result.target_gen") == 1 && is_str(&r, "result.mode", "code"));
    EXPECT(r, num(&r, "result.probation_ticks") == 1);
    EXPECT(r, at(&r, "result.discarded_ticks") == NULL);
    drop(&r);
    CHECK(state_i64(h, "count") == 8 && al_host_tick_count(h) == 6); /* one probation step of v1 */
    r = inspect(h);
    EXPECT(r, is_str(&r, "result.ir_hash", IR_C1) && count(&r, "result.memory.snapshots") == 1);
    EXPECT(r, num(&r, "result.memory.snapshots[0].gen") == 2);
    drop(&r);
    ticks(h, 2);

    /* snapshot mode: code and state of gen 2 when it was superseded (tick 5, count 7) */
    r = call(h, "rollback", "{\"mode\":\"snapshot\",\"probation_ticks\":0}");
    expect_ok(&r);
    EXPECT(r, num(&r, "result.target_gen") == 2 && num(&r, "result.discarded_ticks") == 3);
    EXPECT(r, num(&r, "result.new_gen") == 4 && is_str(&r, "result.mode", "snapshot"));
    EXPECT(r, num(&r, "result.probation_ticks") == 0);
    drop(&r);
    CHECK(state_i64(h, "count") == 7 && al_host_tick_count(h) == 5);
    r = inspect(h);
    EXPECT(r, is_str(&r, "result.ir_hash", IR_C2));
    drop(&r);
    ticks(h, 1);
    CHECK(state_i64(h, "count") == 9);
    EXPECT_LAST(h, "rollback:active:4:-");

    r = call(h, "rollback", "{\"generation\":1,\"mode\":\"snapshot\"}");
    expect_error(&r, "E_ROLLBACK_UNAVAILABLE");
    drop(&r);
    r = call(h, "rollback", "{\"generation\":99}");
    expect_error(&r, "E_ROLLBACK_UNAVAILABLE");
    drop(&r);
    r = call(h, "rollback", "{\"generation\":4}");
    expect_error(&r, "E_ROLLBACK_UNAVAILABLE");
    drop(&r);
    r = call(h, "rollback", "{\"mode\":\"sideways\"}");
    expect_error(&r, "E_BAD_REQUEST");
    drop(&r);

    /* Gen 3's snapshot is v1 at tick 8, count 10; v2 adds two per step. */
    r = call(h, "rollback", "{\"mode\":\"snapshot\",\"probation_ticks\":2}");
    EXPECT(r, ok(&r) && num(&r, "result.probation_ticks") == 2);
    drop(&r);
    CHECK(state_i64(h, "count") == 12 && al_host_tick_count(h) == 10);
    r = call(h, "rollback", "{\"mode\":\"code\",\"probation_ticks\":2}");
    EXPECT(r, ok(&r) && num(&r, "result.probation_ticks") == 2);
    drop(&r);
    CHECK(state_i64(h, "count") == 16 && al_host_tick_count(h) == 12);
    stop(&l);

    l = start_default("cell_flock_v1");
    h = l.h;
    ticks(h, 2);
    patch_ok(h, "cell_flock_v2", IR_F2, IR_F1, NULL);
    r = call(h, "rollback", NULL);
    expect_error(&r, "E_ROLLBACK_NEEDS_MIGRATION");
    drop(&r);
    CHECK(al_host_generation(h) == 2);
    r = call(h, "rollback", "{\"mode\":\"snapshot\",\"generation\":1}");
    EXPECT(r, ok(&r) && num(&r, "result.discarded_ticks") == 1);
    EXPECT(r, num(&r, "result.probation_ticks") == 1 && al_host_tick_count(h) == 3);
    drop(&r);
    r = call(h, "state", NULL);
    EXPECT(r, is_str(&r, "result.type_hash", HS_FLOCK1) && num(&r, "result.value.count") == 3);
    drop(&r);

    /* A rollback whose target traps in probation is itself rolled back (DESIGN.md §7.6):
     * the pre-rollback state and code stay, and the consumed generation is recorded. */
    patch_ok(h, "cell_flock_ptrap", IR_FA, IR_F1, "\"probation_ticks\":0"); /* gen 4 */
    r = call(h, "rollback", "{\"generation\":3}");
    EXPECT(r, ok(&r) && num(&r, "result.new_gen") == 5);
    drop(&r);
    int64_t before = state_i64(h, "count");
    uint64_t tick = al_host_tick_count(h);
    r = call(h, "rollback", "{\"generation\":4}");
    expect_error(&r, "E_PROBATION_TRAP");
    EXPECT(r, flag(&r, "error.details.rolled_back") && is_str(&r, "error.details.fault.phase", "probation"));
    EXPECT(r, is_str(&r, "error.details.fault.trap", "TRAP_ASSERT"));
    drop(&r);
    CHECK(state_i64(h, "count") == before && al_host_tick_count(h) == tick);
    CHECK(al_host_generation(h) == 5 && al_host_status(h) == AL_HOST_RUNNING);
    EXPECT_LAST(h, "rollback:rolled_back:6:E_PROBATION_TRAP");
    r = inspect(h);
    EXPECT(r, is_str(&r, "result.ir_hash", IR_F1));
    drop(&r);
    ticks(h, 1);
    CHECK(state_i64(h, "count") > before);
    stop(&l);
}

/* ---- 10. History and ring eviction ------------------------------------------- */

static void test_history(void)
{
    live_host_t l = start_default("cell_counter_v1");
    al_host_t *h = l.h;
    for (int i = 0; i < 10; i++) {
        ticks(h, 1);
        patch_ok(h, "cell_counter_repair", IR_C1, IR_C1, "\"probation_ticks\":0");
        CHECK(al_host_images_loaded(h) == (size_t)(i < 8 ? i + 2 : 9));
        CHECK(dir_entries(l.gen_dir) == al_host_images_loaded(h));
    }
    CHECK(al_host_generation(h) == 11 && state_i64(h, "count") == 1010);
    reply_t r = inspect(h);
    EXPECT(r, count(&r, "result.history.ring") == 8 && num(&r, "result.history.ring[0].gen") == 3);
    EXPECT(r, count(&r, "result.memory.snapshots") == 1 && num(&r, "result.memory.snapshots[0].gen") == 10);
    drop(&r);
    /* Every superseded generation runs the same program: no default target. */
    r = call(h, "rollback", NULL);
    expect_error(&r, "E_ROLLBACK_UNAVAILABLE");
    drop(&r);
    r = call(h, "rollback", "{\"generation\":2}");
    expect_error(&r, "E_ROLLBACK_UNAVAILABLE"); /* evicted */
    drop(&r);
    r = patch(h, "cell_counter_repair_badhash", IR_C1, IR_C1, NULL);
    expect_error(&r, "E_STATE_HASH_MISMATCH");
    drop(&r);
    r = call(h, "rollback", "{\"generation\":5,\"probation_ticks\":0}");
    EXPECT(r, ok(&r) && num(&r, "result.new_gen") == 12);
    EXPECT(r, num(&r, "result.probation_ticks") == 0);
    drop(&r);
    CHECK(state_i64(h, "count") == 1010 && al_host_tick_count(h) == 10);
    CHECK(al_host_images_loaded(h) == 8); /* gen 12 shares the image of gen 5 */

    r = call(h, "history", NULL);
    expect_ok(&r);
    EXPECT(r, count(&r, "result.entries") == 13);
    int64_t prev = 0;
    for (size_t i = 0; i < 13; i++) {
        char path[64];
        snprintf(path, sizeof(path), "result.entries[%zu].seq", i);
        EXPECT(r, num(&r, path) > prev);
        prev = num(&r, path);
    }
    EXPECT(r, is_str(&r, "result.entries[0].kind", "start") && is_null(&r, "result.entries[0].parent_gen"));
    EXPECT(r, is_str(&r, "result.entries[0].status", "superseded"));
    EXPECT(r, is_str(&r, "result.entries[10].status", "superseded") && num(&r, "result.entries[10].gen") == 11);
    EXPECT(r, is_str(&r, "result.entries[11].status", "rejected") && is_null(&r, "result.entries[11].gen"));
    EXPECT(r, is_str(&r, "result.entries[12].kind", "rollback") && num(&r, "result.entries[12].parent_gen") == 11);
    EXPECT(r, num(&r, "result.entries[12].target_gen") == 5 && is_str(&r, "result.entries[12].status", "active"));
    drop(&r);
    stop(&l);
}

/* ---- 11. Loading safety ------------------------------------------------------- */

static void test_loading_safety(void)
{
    char *work = new_dir("bundles");
    char a[700], p[700];
    snprintf(a, sizeof(a), "%s/a.so", work);
    snprintf(p, sizeof(p), "%s/p.so", work);
    copy_bytes(fx("cell_counter_v1"), a, false);
    al_host_config_t cfg;
    config(&cfg);
    live_host_t l = start_at(&cfg, a);
    al_host_t *h = l.h;
    ticks(h, 2);
    copy_bytes(fx("cell_counter_v3"), a, true); /* rewrite the original in place */
    ticks(h, 2);
    CHECK(state_i64(h, "count") == 4);
    copy_bytes(fx("cell_counter_v2"), p, false);
    reply_t r = patch_at(h, p, IR_C2, IR_C1, "\"probation_ticks\":0");
    expect_ok(&r);
    drop(&r);
    copy_bytes(fx("cell_counter_v3"), p, true); /* a different bundle under a used path */
    r = patch_at(h, p, IR_C3, IR_C2, "\"probation_ticks\":0");
    expect_ok(&r);
    drop(&r);
    r = inspect(h);
    EXPECT(r, is_str(&r, "result.ir_hash", IR_C3));
    drop(&r);
    ticks(h, 1);
    CHECK(state_i64(h, "count") == 7);
    stop(&l);
    CHECK(unlink(a) == 0 && unlink(p) == 0 && rmdir(work) == 0);
    free(work);
}

/* ---- dt ------------------------------------------------------------------------ */

static void test_dt(void)
{
    al_host_config_t cfg;
    config(&cfg);
    cfg.dt_mode = AL_DT_MEASURED;
    live_host_t l = start(&cfg, "cell_counter_v1");
    al_host_t *h = l.h;
    ticks(h, 1);
    CHECK(state_f64(h, "last_dt") == 0.016); /* no previous step: nominal */
    sleep_ms(30);
    ticks(h, 1);
    double dt = state_f64(h, "last_dt");
    CHECK(dt >= 0.030 && dt < 0.160);
    sleep_ms(250);
    ticks(h, 1);
    CHECK(state_f64(h, "last_dt") == 0.16); /* clamped to 10 x nominal */
    sleep_ms(250);
    patch_ok(h, "cell_counter_v2", IR_C2, IR_C1, NULL);
    CHECK(state_f64(h, "last_dt") == 0.016); /* probation: nominal */
    call_ok(h, "pause", NULL);
    sleep_ms(50);
    call_ok(h, "tick", NULL);
    CHECK(state_f64(h, "last_dt") == 0.016); /* single steps: nominal */
    reply_t r = inspect(h);
    EXPECT(r, is_str(&r, "result.timing.dt", "measured"));
    drop(&r);
    stop(&l);

    l = start_default("cell_counter_v1");
    sleep_ms(40);
    ticks(l.h, 2);
    CHECK(state_f64(l.h, "last_dt") == 0.016);
    stop(&l);
}

/* ---- Start-up failures, shutdown, max ticks ----------------------------------- */

static void test_lifecycle(void)
{
    al_host_config_t cfg;
    config(&cfg);
    reply_t r = create_fails(&cfg, "cell_counter_inittrap");
    EXPECT(r, !flag(&r, "ok") && is_str(&r, "error.code", "E_INIT_FAILED"));
    EXPECT(r, is_str(&r, "error.details.fault.trap", "TRAP_ASSERT") && is_str(&r, "error.details.fault.phase", "init"));
    drop(&r);
    config(&cfg);
    r = create_fails(&cfg, "cell_counter_initbad");
    EXPECT(r, is_str(&r, "error.code", "E_INIT_FAILED"));
    EXPECT(r, is_str(&r, "error.details.fault.invariant", "state.step_size > 0"));
    drop(&r);
    config(&cfg);
    r = create_fails(&cfg, NULL);
    EXPECT(r, is_str(&r, "error.code", "E_LOAD_FAILED"));
    drop(&r);
    config(&cfg);
    cfg.grants_set = true;
    r = create_fails(&cfg, "cell_counter_log");
    EXPECT(r, is_str(&r, "error.code", "E_CAP_NOT_GRANTED"));
    drop(&r);
    config(&cfg);
    cfg.gen_dir = "/";
    r = create_fails(&cfg, "cell_counter_v1");
    EXPECT(r, is_str(&r, "error.code", "E_INIT_FAILED"));
    drop(&r);

    /* max ticks */
    config(&cfg);
    cfg.max_ticks = 3;
    live_host_t l = start(&cfg, "cell_counter_v1");
    int status = -1;
    ticks(l.h, 2);
    CHECK(!al_host_should_exit(l.h, &status));
    ticks(l.h, 1);
    CHECK(al_host_should_exit(l.h, &status) && status == 0);
    ticks(l.h, 5);
    CHECK(al_host_tick_count(l.h) == 3);
    stop(&l);

    /* shutdown order: final checkpoint, then destroy once; never on a parked cell */
    reset_recorder();
    config(&cfg);
    cfg.store.before_destroy = st_before_destroy;
    l = start(&cfg, "cell_counter_log");
    ticks(l.h, 2);
    r = call(l.h, "shutdown", NULL);
    expect_ok(&r);
    drop(&r);
    CHECK(al_host_should_exit(l.h, &status) && status == 0);
    CHECK(rec_find("checkpoint", 0) == 0 && rec_find("log:destroy", 0) == 1 && nevents == 2);
    ticks(l.h, 2);
    CHECK(al_host_tick_count(l.h) == 2);
    r = call(l.h, "inspect", NULL);
    expect_error(&r, "E_SHUTTING_DOWN");
    drop(&r);
    stop(&l);
    CHECK(nevents == 2); /* destroy does not run twice */

    nevents = 0;
    cfg.start_paused = true;
    l = start(&cfg, "cell_counter_log");
    CHECK(al_host_status(l.h) == AL_HOST_PAUSED && al_host_tick_count(l.h) == 0);
    ticks(l.h, 2);
    CHECK(al_host_tick_count(l.h) == 0);
    stop(&l); /* paused is an orderly state: destroy runs */
    CHECK(rec_count("checkpoint") == 1 && rec_count("log:destroy") == 1);

    nevents = 0;
    cfg.start_paused = false;
    l = start(&cfg, "cell_counter_log");
    patch_ok(l.h, "cell_counter_logtrap", IR_CL2, IR_CL, "\"probation_ticks\":0");
    ticks(l.h, 1);
    CHECK(al_host_status(l.h) == AL_HOST_PARKED);
    call_ok(l.h, "shutdown", NULL);
    CHECK(rec_count("checkpoint") == 1 && rec_count("log:destroy") == 0);
    stop(&l);
}

/* ---- 12. Tier 2 ---------------------------------------------------------------- */

static bool recommends_restart(const reply_t *r)
{
    const char *advice = str(r, "result.restart_advice");
    return flag(r, "result.tainted") && advice && strstr(advice, "restart");
}

static void test_tier2(void)
{
    live_host_t l = start_default("cell_counter_v1");
    al_host_t *h = l.h;
    ticks(h, 2);
    patch_ok(h, "cell_counter_null", IR_CN, IR_C1, "\"probation_ticks\":0");
    ticks(h, 1);
    reply_t r = inspect(h);
    EXPECT(r, is_str(&r, "result.status", "parked") && flag(&r, "result.tainted"));
    EXPECT(r, recommends_restart(&r));
    EXPECT(r, is_str(&r, "result.last_fault.kind", "signal") && num(&r, "result.last_fault.signal") > 0);
    EXPECT(r, is_null(&r, "result.last_fault.site") && is_null(&r, "result.last_fault.function"));
    EXPECT(r, flag(&r, "result.last_fault.validation.valid") && flag(&r, "result.last_fault.tainted"));
    drop(&r);
    CHECK(state_i64(h, "count") == 3); /* the step had already advanced the counter */
    r = call(h, "rollback", NULL);
    EXPECT(r, ok(&r) && num(&r, "result.target_gen") == 1);
    drop(&r);
    CHECK(al_host_status(h) == AL_HOST_RUNNING);
    ticks(h, 1);
    CHECK(state_i64(h, "count") == 5);
    r = inspect(h);
    EXPECT(r, recommends_restart(&r));
    drop(&r);
    stop(&l);

    /* A step that never reaches a safepoint: the forced backstop, reported as a timeout. */
    al_host_config_t cfg;
    config(&cfg);
    cfg.step_deadline_ms = 20;
    l = start(&cfg, "cell_counter_v1");
    patch_ok(l.h, "cell_counter_spin", IR_CS, IR_C1, "\"probation_ticks\":0");
    call_ok(l.h, "pause", NULL);
    al_guard_set_grace(al_host_guard(l.h), 20);
    r = call(l.h, "tick", NULL);
    expect_error(&r, "E_STEP_TIMEOUT");
    EXPECT(r, flag(&r, "error.details.fault.forced") && is_str(&r, "error.details.fault.trap", "TRAP_DEADLINE"));
    EXPECT(r, is_str(&r, "error.details.fault.kind", "signal") && is_null(&r, "error.details.fault.site"));
    drop(&r);
    r = call(l.h, "state", NULL);
    expect_ok(&r);
    drop(&r);
    stop(&l);
}

/* ---- 13. Extension interface and commit participants --------------------------- */

static void m_echo(al_host_t *host, const al_host_req_t *req, al_host_reply_t *reply, void *user)
{
    const char *word;
    if (!al_host_param_string(req, reply, "word", "none", &word)) return;
    al_json_t *j = al_host_reply_result(reply);
    CHECK(al_json_key(j, "word") && al_json_string(j, word) && al_json_key(j, "gen") &&
          al_json_u64(j, al_host_generation(host)) && al_json_key(j, "user") && al_json_bool(j, user != NULL));
}

static void test_invalid_state(void)
{
    live_host_t l = start_default("cell_flock_v1");
    al_host_t *h = l.h;
    ticks(h, 2);
    /* A signal on probation must not quarantine the restored pre-patch clone. */
    reply_t r = patch(h, "cell_flock_invalid", IR_FD, IR_F1, NULL);
    expect_error(&r, "E_PROBATION_TRAP");
    drop(&r);
    CHECK(state_i64(h, "count") == 2);
    patch_ok(h, "cell_flock_invalid", IR_FD, IR_F1, "\"probation_ticks\":0");
    uint64_t damaged_gen = al_host_generation(h);
    ticks(h, 1);
    r = inspect(h);
    EXPECT(r, is_str(&r, "result.status", "parked") && flag(&r, "result.tainted"));
    EXPECT(r, !flag(&r, "result.last_fault.validation.valid") &&
              is_str(&r, "result.last_fault.validation.reason", "invalid counts"));
    drop(&r);
    /* Exercise the extension dispatch used by units and checkpoints. */
    const char *extensions[] = {"eval", "exec", "call", "checkpoint"};
    for (size_t i = 0; i < sizeof(extensions) / sizeof(*extensions); i++)
        CHECK(al_host_register_method(h, extensions[i], m_echo, NULL));
    const char *blocked[] = {"resume", "tick", "state", "rollback", "eval", "exec", "call", "checkpoint"};
    for (size_t i = 0; i < sizeof(blocked) / sizeof(*blocked); i++) {
        r = call(h, blocked[i], NULL);
        expect_error(&r, "E_STATE_INVALID");
        drop(&r);
    }
    r = patch(h, "cell_flock_fixed", IR_F8, IR_FD, NULL);
    expect_error(&r, "E_STATE_INVALID");
    drop(&r);
    r = patch(h, "cell_flock_v2", IR_F2, IR_FD, NULL);
    expect_error(&r, "E_STATE_INVALID");
    drop(&r);
    al_host_error_t err;
    al_host_error_init(&err);
    CHECK(!al_host_snapshot_take(h, &err) && strcmp(err.code, "E_STATE_INVALID") == 0);
    r = call(h, "rollback", "{\"mode\":\"snapshot\",\"generation\":999}");
    expect_error(&r, "E_ROLLBACK_UNAVAILABLE");
    drop(&r);
    r = call(h, "resume", NULL);
    expect_error(&r, "E_STATE_INVALID");
    drop(&r);
    call_ok(h, "rollback", "{\"mode\":\"snapshot\",\"generation\":1,\"probation_ticks\":0}");
    CHECK(state_i64(h, "count") == 2 && al_host_tainted(h));
    r = inspect(h);
    EXPECT(r, recommends_restart(&r));
    drop(&r);
    ticks(h, 1);
    CHECK(state_i64(h, "count") == 3);
    r = call(h, "rollback", "{\"mode\":\"snapshot\",\"generation\":%llu}", (unsigned long long)damaged_gen);
    expect_error(&r, "E_ROLLBACK_UNAVAILABLE");
    drop(&r);
    stop(&l);
}

static bool load_state(void *user, al_host_t *host, al_host_recovery_t *out, al_host_error_t *err)
{
    (void)user;
    (void)host;
    (void)err;
    rec("load_state");
    const al_type_desc_t *t = &out->desc->types[out->desc->state_type];
    out->domain = al_domain_create(out->mem_limit);
    out->state = al_domain_alloc(out->domain, t->size, t->align);
    int64_t fields[4] = {42, 1, 0, 9};
    memcpy(out->state, fields, sizeof(fields));
    static const char *const grants[] = {"log"};
    out->gen = 5;
    out->commit_seq = 9;
    out->tick = 77;
    out->next_gen = 8;
    out->next_seq = 20;
    out->grants = grants;
    out->grant_count = 1;
    out->grants_set = true;
    return true;
}

static void test_extension(void)
{
    reset_recorder();
    al_host_config_t cfg;
    config(&cfg);
    al_host_config_add_observer(&cfg, &recorder);
    cfg.store = (al_host_store_t){.reserve_gen = st_reserve, .commit = st_commit};
    live_host_t l = start(&cfg, "cell_counter_v1");
    al_host_t *h = l.h;
    /* root activation: reservation, vetoes, terminal participant, then observers */
    CHECK(rec_find("reserve:1", 0) == 0 && rec_find("oncommit:start:1", 0) == 1);
    CHECK(rec_find("store:start:gen1:seq1:parent0:target0:dirty0:prob0:grants0", 0) == 2);
    CHECK(rec_find("ev:hist:start:active:1", 0) == 3 && nevents == 4);

    int marker = 1;
    CHECK(al_host_register_method(h, "echo", m_echo, &marker));
    reply_t r = call(h, "echo", "{\"word\":\"hi\"}");
    EXPECT(r, ok(&r) && is_str(&r, "result.word", "hi") && num(&r, "result.gen") == 1 && flag(&r, "result.user"));
    drop(&r);

    /* probation 0 commits without running a step */
    nevents = 0;
    ticks(h, 2);
    r = patch(h, "cell_counter_v2", IR_C2, IR_C1, "\"probation_ticks\":0");
    expect_ok(&r);
    drop(&r);
    CHECK(al_host_tick_count(h) == 2 && state_i64(h, "ticks") == 2);
    const char *order[] = {"reserve:2", "ev:activate:2", "oncommit:patch:2",
                           "store:patch:gen2:seq2:parent1:target0:dirty1:prob0:grants0",
                           "ev:hist:start:superseded:1", "ev:hist:patch:active:2"};
    for (size_t i = 0; i < sizeof(order) / sizeof(order[0]); i++)
        if (rec_find(order[i], 0) != (long)i) { dump_events(); FAIL("expected %s at %zu", order[i], i); }
    CHECK(nevents == 6 && last_commit.parent_seq == 1 && strcmp(last_commit.desc->ir_hash, IR_C2) == 0);

    /* an observer veto after successful probation: no store call, rollback */
    nevents = 0;
    veto_next = true;
    char *before = state_text(h);
    r = patch(h, "cell_counter_v3", IR_C3, IR_C2, "\"grant\":[\"log\"]");
    expect_error(&r, "E_STORE_WRITE");
    EXPECT(r, flag(&r, "error.details.rolled_back") && flag(&r, "error.details.vetoed"));
    drop(&r);
    CHECK(rec_count("store:") == 0 && rec_count("oncommit:patch:3") == 1);
    CHECK(rec_count("ev:hist:patch:rolled_back:3") == 1 && rec_count("ev:hist:patch:active") == 0);
    expect_untouched(h, before, 2, 0);
    free(before);
    veto_next = false;

    /* the store refuses before journal publication */
    nevents = 0;
    store_outcome = AL_HOST_STORE_VETO;
    r = patch(h, "cell_counter_v3", IR_C3, IR_C2, NULL);
    expect_error(&r, "E_STORE_WRITE");
    EXPECT(r, flag(&r, "error.details.rolled_back"));
    drop(&r);
    CHECK(rec_find("oncommit:patch:4", 0) < rec_find("store:patch:gen4", 0));
    CHECK(rec_count("ev:hist:patch:rolled_back:4") == 1 && al_host_generation(h) == 2);

    /* a failed reservation consumes the number but activates nothing */
    nevents = 0;
    store_outcome = AL_HOST_STORE_COMMITTED;
    reserve_fails = true;
    r = patch(h, "cell_counter_v3", IR_C3, IR_C2, NULL);
    expect_error(&r, "E_STORE_WRITE");
    EXPECT(r, !flag(&r, "error.details.rolled_back"));
    drop(&r);
    CHECK(rec_count("ev:activate") == 0 && rec_count("oncommit") == 0);
    reserve_fails = false;

    /* committed (a failed cache update is the store's business): exactly one publication */
    nevents = 0;
    r = patch(h, "cell_counter_v3", IR_C3, IR_C2, "\"probation_ticks\":0");
    EXPECT(r, ok(&r) && num(&r, "result.new_gen") == 6);
    drop(&r);
    CHECK(rec_count("store:") == 1 && rec_count("ev:hist:patch:active:6") == 1);
    CHECK(rec_find("store:patch:gen6:seq", 0) >= 0 && strstr(events[rec_find("store:", 0)], "dirty0"));

    /* rollback: the parent is the active commit, the target supplies the artifact */
    nevents = 0;
    r = call(h, "rollback", "{\"generation\":2,\"probation_ticks\":0}");
    expect_ok(&r);
    drop(&r);
    CHECK(last_commit.transition == AL_HOST_TR_ROLLBACK_CODE && last_commit.parent_gen == 6);
    CHECK(last_commit.target_gen == 2 && last_commit.target_seq == 2 && last_commit.gen == 7);

    /* an uncertain outcome stops all further service */
    nevents = 0;
    store_outcome = AL_HOST_STORE_INDETERMINATE;
    ticks(h, 1);
    r = call(h, "rollback", "{\"generation\":6,\"probation_ticks\":0}");
    expect_error(&r, "E_STORE_WRITE");
    EXPECT(r, flag(&r, "error.details.indeterminate") && at(&r, "error.details.rolled_back") == NULL);
    drop(&r);
    int status = -1;
    CHECK(al_host_should_exit(h, &status) && status == AL_HOST_EXIT_FAULT);
    uint64_t tick = al_host_tick_count(h);
    ticks(h, 3);
    CHECK(al_host_tick_count(h) == tick && rec_count("ev:hist") == 0);
    r = call(h, "inspect", NULL);
    expect_error(&r, "E_SHUTTING_DOWN");
    drop(&r);
    stop(&l);

    /* load_state replaces init: counters and grants restored without live events */
    reset_recorder();
    config(&cfg);
    al_host_config_add_observer(&cfg, &recorder);
    cfg.store = (al_host_store_t){.reserve_gen = st_reserve, .commit = st_commit, .load_state = load_state};
    l = start(&cfg, "cell_counter_v1");
    h = l.h;
    CHECK(nevents == 1 && rec_find("load_state", 0) == 0);
    r = inspect(h);
    EXPECT(r, num(&r, "result.generation") == 5 && num(&r, "result.tick") == 77);
    EXPECT(r, is_str(&r, "result.caps.granted[0]", "log") && !flag(&r, "result.dirty"));
    drop(&r);
    CHECK(state_i64(h, "count") == 42);
    r = patch(h, "cell_counter_v2", IR_C2, IR_C1, "\"probation_ticks\":0");
    EXPECT(r, ok(&r) && num(&r, "result.new_gen") == 8);
    drop(&r);
    CHECK(rec_find("reserve:8", 0) >= 0 && last_commit.seq >= 20 && last_commit.parent_seq == 9);
    CHECK(last_commit.grant_count == 1 && !last_commit.dirty_since_parent);
    stop(&l);
}

/* ---- Replay building blocks ----------------------------------------------------- */

static void test_building_blocks(void)
{
    live_host_t l = start_default("cell_flock_v1");
    al_host_t *h = l.h;
    al_host_error_t err;
    al_host_error_init(&err);
    al_host_image_t *img = al_host_image_load(h, fx("cell_flock_v2"), AL_CELL_DESCRIBE_SYMBOL, &err);
    CHECK(img);
    const al_cell_descriptor_t *d = al_host_image_descriptor(img);
    al_fnptr_t slots[4] = {0};
    al_host_lineage_t lin = {IR_F2, IR_F1, HS_FLOCK1, NULL, 0};
    CHECK(al_host_cell_gates(h, img, &lin, slots, &err));
    al_host_lineage_t stale = {IR_F2, IR_F3, HS_FLOCK1, NULL, 0};
    CHECK(!al_host_cell_gates(h, img, &stale, slots, &err) && strcmp(err.code, "E_PATCH_STALE_BASE") == 0);
    al_host_error_init(&err);
    al_host_lineage_t wrong = {IR_F1, IR_F1, HS_FLOCK1, NULL, 0};
    CHECK(!al_host_cell_gates(h, img, &wrong, slots, &err) && strcmp(err.code, "E_BUNDLE_MISMATCH") == 0);
    al_host_error_init(&err);
    void *state = NULL;
    al_domain_t *domain = NULL;
    CHECK(al_host_migrate(h, d, slots, al_host_live_state(h), 100, &state, &domain, &err));
    const char *reason = NULL;
    CHECK(al_reflect_validate(d->types, d->state_type, state, &reason));
    al_domain_destroy(domain);
    al_host_image_unload(h, img);

    img = al_host_image_load(h, fx("cell_flock_migtrap"), AL_CELL_DESCRIBE_SYMBOL, &err);
    CHECK(img);
    CHECK(!al_host_migrate(h, al_host_image_descriptor(img), slots, al_host_live_state(h), 100, &state,
                           &domain, &err));
    CHECK(strcmp(err.code, "E_MIGRATION_TRAP") == 0 && err.fault.present);
    al_host_image_unload(h, img);
    CHECK(al_host_generation(h) == 1 && al_host_images_loaded(h) == 1);
    stop(&l);
}

/* ---- Domain quotas, invariant traps and a veto after probation ----------------- */

static void test_quotas(void)
{
    reset_recorder();
    al_host_config_t cfg;
    config(&cfg);
    cfg.mem_limit = 256;
    cfg.grants_set = true;
    al_host_config_add_observer(&cfg, &recorder);
    live_host_t l = start(&cfg, "cell_flock_v1");
    al_host_t *h = l.h;
    ticks(h, 1);
    char *before = state_text(h);
    size_t live_bytes = al_domain_bytes(al_host_live_domain(h));
    CHECK(live_bytes <= 256);

    reply_t r = patch(h, "cell_flock_migbig", IR_F6, IR_F1, NULL); /* candidate exceeds its quota */
    expect_error(&r, "E_MIGRATION_TRAP");
    EXPECT(r, is_str(&r, "error.details.fault.trap", "TRAP_OOM"));
    drop(&r);
    expect_untouched(h, before, 1, 0);

    veto_next = true;
    r = patch(h, "cell_flock_v2", IR_F2, IR_F1, "\"grant\":[\"log\"],\"probation_ticks\":2");
    expect_error(&r, "E_STORE_WRITE");
    EXPECT(r, flag(&r, "error.details.rolled_back"));
    drop(&r);
    expect_untouched(h, before, 1, 0);
    EXPECT_LAST(h, "patch:rolled_back:2:E_STORE_WRITE");
    r = inspect(h);
    EXPECT(r, count(&r, "result.memory.snapshots") == 0 && is_str(&r, "result.ir_hash", IR_F1));
    EXPECT(r, num(&r, "result.memory.live.bytes") == (int64_t)live_bytes);
    drop(&r);
    veto_next = false;

    /* code-only with a full snapshot: live and clone each within the quota */
    r = patch(h, "cell_flock_ptrap", IR_FA, IR_F1, NULL);
    expect_error(&r, "E_PROBATION_TRAP");
    drop(&r);
    expect_untouched(h, before, 1, 0);

    r = patch(h, "cell_flock_v2", IR_F2, IR_F1, "\"grant\":[\"log\"]");
    EXPECT(r, ok(&r) && num(&r, "result.new_gen") == 4);
    drop(&r);
    r = inspect(h);
    int64_t live = num(&r, "result.memory.live.bytes"), snap = num(&r, "result.memory.snapshots[0].bytes");
    EXPECT(r, live <= 256 && snap <= 256 && num(&r, "result.memory.total_bytes") == live + snap);
    EXPECT(r, live + snap > 256 && num(&r, "result.memory.limit") == 256);
    EXPECT(r, is_str(&r, "result.caps.granted[0]", "log") && is_str(&r, "result.ir_hash", IR_F2));
    drop(&r);
    free(before);
    stop(&l);
}

/* ---- main ------------------------------------------------------------------------ */

static void *cell_main(void *arg)
{
    (void)arg;
    static const struct { const char *name; void (*fn)(void); } tests[] = {
        {"basics", test_basics}, {"swaps", test_swaps}, {"gates", test_gates},
        {"migration_failures", test_migration_failures}, {"probation", test_probation},
        {"snapshot_none", test_snapshot_none}, {"park", test_park}, {"on_fault", test_on_fault},
        {"rollback", test_rollback}, {"history", test_history}, {"loading_safety", test_loading_safety},
        {"dt", test_dt}, {"lifecycle", test_lifecycle}, {"extension", test_extension},
        {"quotas", test_quotas}, {"building_blocks", test_building_blocks},
        {"invalid_state", test_invalid_state},
        {"tier2", test_tier2}, /* last: a tier-2 event taints the process */
    };
    const char *only = getenv("AL_TEST_HOST_ONLY");
    for (size_t i = 0; i < sizeof(tests) / sizeof(tests[0]); i++) {
        if (only && strcmp(only, tests[i].name) != 0) continue;
        tests[i].fn();
        fprintf(stderr, "  host: %s ok\n", tests[i].name);
    }
    return NULL;
}

int main(void)
{
    const struct rlimit no_core = {0, 0};
    CHECK(setrlimit(RLIMIT_CORE, &no_core) == 0);
    alarm(120);
    build_dir = getenv("AGENTLANG_BUILD_DIR");
    if (!build_dir) build_dir = "build";
    const char *tmp = getenv("TMPDIR");
    snprintf(tmp_root, sizeof(tmp_root), "%s/al-test-host-XXXXXX", tmp && *tmp ? tmp : "/tmp");
    CHECK(mkdtemp(tmp_root));
    al_platform_set_log_sink(log_sink, NULL);

    /* The initial thread grows its stack on demand: the guard refuses it. */
    al_host_config_t cfg;
    config(&cfg);
    reply_t r = create_fails(&cfg, "cell_counter_v1");
    EXPECT(r, is_str(&r, "error.code", "E_INIT_FAILED"));
    drop(&r);

    CHECK(al_host_run_cell_thread(0, cell_main, NULL, NULL) == 0);
    al_platform_set_log_sink(NULL, NULL);
    CHECK(rmdir(tmp_root) == 0);
    return 0;
}
