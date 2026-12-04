#define _XOPEN_SOURCE 700
/* Durable generation store (DESIGN.md §7.8): layout and journal, the publication
 * failure table through the fault hook, torn and corrupt journals, result and
 * optional anchors, retention, restart with and without --restore (lineage
 * replay, fallback, broken lineage), exec and fault records, and the
 * agentlang-host extension glue. */
#include "agentlang_host.h"
#include "agentlang_platform.h"
#include "agentlang_store.h"
#include "agentlang_unit.h"
#include "fixtures/unit_fixture.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

/* ---- Harness --------------------------------------------------------------- */

#define FAIL(...) do { fprintf(stderr, "%s:%d: ", __FILE__, __LINE__); \
    fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); abort(); } while (0)
#define CHECK(cond) do { if (!(cond)) FAIL("check failed: %s", #cond); } while (0)
#define EXPECT(r, cond) do { if (!(cond)) FAIL("check failed: %s\nreply: %s", #cond, (r).text); } while (0)

typedef struct path {
    char p[600];
} path_t;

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

/* A formatted path in a small rotating pool: valid for the next 15 calls. */
static const char *P(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static const char *P(const char *fmt, ...)
{
    static char pool[16][1024];
    static unsigned next;
    char *p = pool[next++ % 16];
    va_list a;
    va_start(a, fmt);
    int n = vsnprintf(p, sizeof(pool[0]), fmt, a);
    va_end(a);
    CHECK(n > 0 && (size_t)n < sizeof(pool[0]));
    return p;
}

static path_t new_dir(const char *prefix)
{
    path_t d;
    snprintf(d.p, sizeof(d.p), "%s/%s-%u", tmp_root, prefix, ++dir_counter);
    CHECK(mkdir(d.p, 0700) == 0);
    return d;
}

static int remove_entry(const char *path, const struct stat *st, int flag, struct FTW *ftw)
{
    (void)st;
    (void)flag;
    (void)ftw;
    return remove(path);
}

static void remove_tree(const char *dir)
{
    CHECK(nftw(dir, remove_entry, 16, FTW_DEPTH | FTW_PHYS) == 0);
}

static char *slurp(const char *path, size_t *len)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) FAIL("cannot open %s: %s", path, strerror(errno));
    struct stat st;
    CHECK(fstat(fd, &st) == 0);
    size_t n = (size_t)st.st_size, got = 0;
    char *buf = malloc(n + 1);
    CHECK(buf);
    while (got < n) {
        ssize_t k = read(fd, buf + got, n - got);
        CHECK(k > 0);
        got += (size_t)k;
    }
    buf[n] = '\0';
    CHECK(close(fd) == 0);
    if (len) *len = n;
    return buf;
}

static void spit(const char *path, const char *data, size_t len)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    CHECK(fd >= 0);
    CHECK(write(fd, data, len) == (ssize_t)len);
    CHECK(close(fd) == 0);
}

static void append_text(const char *path, const char *text)
{
    int fd = open(path, O_WRONLY | O_APPEND);
    CHECK(fd >= 0);
    CHECK(write(fd, text, strlen(text)) == (ssize_t)strlen(text));
    CHECK(close(fd) == 0);
}

static bool exists(const char *path)
{
    struct stat st;
    return lstat(path, &st) == 0;
}

static long long size_of(const char *path)
{
    struct stat st;
    CHECK(stat(path, &st) == 0);
    return (long long)st.st_size;
}

static unsigned mode_of(const char *path)
{
    struct stat st;
    CHECK(stat(path, &st) == 0);
    return (unsigned)(st.st_mode & 07777);
}

static size_t entries(const char *dir)
{
    DIR *d = opendir(dir);
    CHECK(d);
    size_t n = 0;
    for (struct dirent *e; (e = readdir(d));)
        if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) n++;
    closedir(d);
    return n;
}

static bool has_temporaries(const char *dir)
{
    DIR *d = opendir(dir);
    CHECK(d);
    bool found = false;
    for (struct dirent *e; (e = readdir(d));) found = found || strncmp(e->d_name, ".tmp-", 5) == 0;
    closedir(d);
    return found;
}

/* Flips one byte: offset >= 0 from the start, < 0 from the end. */
static void flip_byte(const char *path, long long offset)
{
    size_t n;
    char *b = slurp(path, &n);
    size_t at = offset >= 0 ? (size_t)offset : n - (size_t)-offset;
    CHECK(at < n);
    b[at] ^= 0x5a;
    spit(path, b, n);
    free(b);
}

static void sha_file(const char *path, char hex[65])
{
    size_t n;
    char *b = slurp(path, &n);
    al_sha256_t h;
    al_sha256_init(&h);
    al_sha256_update(&h, b, n);
    unsigned char d[32];
    al_sha256_final(&h, d);
    al_sha256_hex(d, hex);
    free(b);
}

static void quiet_log(void *user, const char *bytes, size_t len)
{
    (void)user;
    (void)bytes;
    (void)len;
}

/* ---- Replies ---------------------------------------------------------------- */

typedef struct reply {
    al_json_doc_t doc;
    const al_json_value_t *root;
    char *text;
} reply_t;

static reply_t parse_text(const char *text)
{
    reply_t r = {0};
    CHECK(text);
    r.text = strdup(text);
    CHECK(r.text);
    if (!al_json_parse(&r.doc, r.text, strlen(r.text), NULL)) FAIL("not JSON: %s", r.text);
    r.root = al_json_root(&r.doc);
    return r;
}

static void drop(reply_t *r)
{
    al_json_doc_destroy(&r->doc);
    free(r->text);
}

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

static bool is_str(const reply_t *r, const char *path, const char *want)
{
    const char *s = al_json_get_string(&r->doc, at(r, path), NULL);
    return s && strcmp(s, want) == 0;
}

static int64_t num(const reply_t *r, const char *path)
{
    int64_t v;
    if (!al_json_get_i64(at(r, path), &v)) FAIL("%s is not an integer in %s", path, r->text);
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

/* ---- Requests ---------------------------------------------------------------- */

static reply_t call(al_host_t *h, const char *method, const char *fmt, ...)
{
    char params[2048], request[2400];
    va_list a;
    va_start(a, fmt);
    vsnprintf(params, sizeof(params), fmt ? fmt : "{}", a);
    va_end(a);
    snprintf(request, sizeof(request), "{\"v\":1,\"id\":\"t\",\"method\":\"%s\",\"params\":%s}", method, params);
    al_json_doc_t req = {0};
    CHECK(al_json_parse(&req, request, strlen(request), NULL));
    al_json_t out = {0};
    al_host_request(h, &req, al_json_root(&req), &out);
    al_json_doc_destroy(&req);
    reply_t r = parse_text(al_json_data(&out));
    al_json_destroy(&out);
    return r;
}

static reply_t patch(al_host_t *h, const char *fixture, const char *ir, const char *base, unsigned probation)
{
    return call(h, "patch", "{\"so_path\":\"%s\",\"ir_hash\":\"%s\",\"base_ir_hash\":\"%s\",\"probation_ticks\":%u}",
                fx(fixture), ir, base, probation);
}

static uint64_t patch_ok(al_host_t *h, const char *fixture, const char *ir, const char *base, unsigned probation)
{
    reply_t r = patch(h, fixture, ir, base, probation);
    expect_ok(&r);
    uint64_t gen = (uint64_t)num(&r, "result.new_gen");
    drop(&r);
    return gen;
}

static reply_t rollback(al_host_t *h, uint64_t gen, const char *mode, unsigned probation)
{
    return call(h, "rollback", "{\"generation\":%llu,\"mode\":\"%s\",\"probation_ticks\":%u}",
                (unsigned long long)gen, mode, probation);
}

static uint64_t rollback_ok(al_host_t *h, uint64_t gen, const char *mode, unsigned probation)
{
    reply_t r = rollback(h, gen, mode, probation);
    expect_ok(&r);
    uint64_t g = (uint64_t)num(&r, "result.new_gen");
    drop(&r);
    return g;
}

static reply_t exec_unit(al_host_t *h, const char *unit)
{
    return call(h, "exec", "{\"so_path\":\"%s\",\"base_ir_hash\":\"%s\"}", fx(unit), UNIT_IR2);
}

static int64_t state_i64(al_host_t *h, const char *path)
{
    reply_t r = call(h, "state", "{\"path\":\"%s\"}", path);
    expect_ok(&r);
    int64_t v = num(&r, "result.value");
    drop(&r);
    return v;
}

static char *state_text(al_host_t *h)
{
    reply_t r = call(h, "state", NULL);
    expect_ok(&r);
    char *text = strdup(r.text);
    CHECK(text);
    drop(&r);
    return text;
}

static void ticks(al_host_t *h, unsigned n)
{
    while (n--) al_host_tick(h);
}

/* The checkpoint method; returns the seq its file is named after. */
static uint64_t checkpoint_ok(al_host_t *h, uint64_t tick)
{
    reply_t r = call(h, "checkpoint", NULL);
    EXPECT(r, ok(&r) && num(&r, "result.tick") == (int64_t)tick && num(&r, "result.bytes") > 0);
    const char *path = al_json_get_string(&r.doc, at(&r, "result.path"), NULL);
    CHECK(path && path[0] == '/' && strstr(path, "/checkpoints/"));
    uint64_t seq = strtoull(strrchr(path, '/') + 1, NULL, 10);
    CHECK(size_of(path) == num(&r, "result.bytes"));
    drop(&r);
    return seq;
}

/* ---- Store files --------------------------------------------------------------- */

static const char *journal_of(const char *store)
{
    return P("%s/journal.ndjson", store);
}

static const char *ckpt(const char *store, uint64_t seq)
{
    return P("%s/checkpoints/%llu.alstate", store, (unsigned long long)seq);
}

static size_t journal_count(const char *store)
{
    size_t n, lines = 0;
    char *b = slurp(journal_of(store), &n);
    for (size_t i = 0; i < n; i++) lines += b[i] == '\n';
    free(b);
    return lines;
}

/* Journal line index (negative: from the end) as JSON. */
static reply_t journal_rec(const char *store, long index)
{
    size_t total = journal_count(store), n;
    size_t want = index < 0 ? total - (size_t)-index : (size_t)index;
    CHECK(want < total);
    char *b = slurp(journal_of(store), &n);
    for (size_t i = 0, line = 0, start = 0; i < n; i++) {
        if (b[i] != '\n') continue;
        if (line++ == want) {
            b[i] = '\0';
            reply_t r = parse_text(b + start);
            free(b);
            return r;
        }
        start = i + 1;
    }
    FAIL("no journal line %ld", index);
}

/* The first record of type whose integer key equals value (key NULL: the first of type). */
static reply_t record_where(const char *store, const char *type, const char *key, int64_t value)
{
    size_t total = journal_count(store);
    for (size_t i = 0; i < total; i++) {
        reply_t r = journal_rec(store, (long)i);
        if (is_str(&r, "type", type) &&
            (!key || (al_json_kind(at(&r, key)) != AL_JSON_NULL && num(&r, key) == value)))
            return r;
        drop(&r);
    }
    FAIL("no %s record with %s %lld in %s", type, key ? key : "-", (long long)value, store);
}

static reply_t commit_of(const char *store, uint64_t gen)
{
    return record_where(store, "commit", "gen", (int64_t)gen);
}

static size_t records_where(const char *store, const char *type, const char *key, int64_t value)
{
    size_t total = journal_count(store), found = 0;
    for (size_t i = 0; i < total; i++) {
        reply_t r = journal_rec(store, (long)i);
        if (is_str(&r, "type", type) &&
            (!key || (al_json_kind(at(&r, key)) != AL_JSON_NULL && num(&r, key) == value)))
            found++;
        drop(&r);
    }
    return found;
}

static int64_t commit_seq(const char *store, uint64_t gen)
{
    reply_t c = commit_of(store, gen);
    int64_t seq = num(&c, "seq");
    drop(&c);
    return seq;
}

static void commit_artifact(const char *store, uint64_t gen, char id[65])
{
    reply_t c = commit_of(store, gen);
    const char *a = al_json_get_string(&c.doc, at(&c, "artifact"), NULL);
    CHECK(a && strlen(a) == 64);
    memcpy(id, a, 65);
    drop(&c);
}

static void drop_last_line(const char *store)
{
    size_t n;
    char *b = slurp(journal_of(store), &n);
    CHECK(n > 0 && b[n - 1] == '\n');
    size_t end = n - 1;
    while (end > 0 && b[end - 1] != '\n') end--;
    spit(journal_of(store), b, end);
    free(b);
}

static void expect_head(const char *store, int64_t seq)
{
    char *b = slurp(P("%s/HEAD", store), NULL), want[32];
    snprintf(want, sizeof(want), "%lld\n", (long long)seq);
    if (strcmp(b, want) != 0) FAIL("HEAD is %s, expected %s", b, want);
    free(b);
}

/* ---- Failure injection ------------------------------------------------------------ */

typedef struct armed {
    const char *point;
    int mode;
    unsigned skip;
} armed_t;

static armed_t armed[4];

/* Each armed point fires once, after skipping its first `skip` consultations. */
static int hook(void *user, const char *point)
{
    (void)user;
    for (size_t i = 0; i < sizeof(armed) / sizeof(armed[0]); i++) {
        armed_t *a = &armed[i];
        if (!a->point || strcmp(a->point, point) != 0) continue;
        if (a->skip) {
            a->skip--;
            continue;
        }
        int mode = a->mode;
        a->point = NULL;
        return mode;
    }
    return AL_STORE_PROCEED;
}

static void arm(const char *point, int mode, unsigned skip)
{
    for (size_t i = 0; i < sizeof(armed) / sizeof(armed[0]); i++) {
        if (armed[i].point) continue;
        armed[i] = (armed_t){point, mode, skip};
        return;
    }
    FAIL("too many armed points");
}

static void disarm(void)
{
    memset(armed, 0, sizeof(armed));
}

static bool armed_left(void)
{
    for (size_t i = 0; i < sizeof(armed) / sizeof(armed[0]); i++)
        if (armed[i].point) return true;
    return false;
}

/* ---- Sessions: a store and its host, as agentlang-host wires them --------------------- */

typedef struct launch {
    const char *cell; /* fixture name; NULL: the stored head */
    bool restore, unit, restore_on_fault, grants_set;
    uint32_t keep, grant_count;
    const char *const *grants;
} launch_t;

typedef struct session {
    al_store_t *s;
    al_host_t *h;
    path_t store, gen_dir;
} session_t;

static void finish_gen_dir(session_t *se)
{
    /* Every private copy is unlinked when its image is unloaded. */
    CHECK(entries(se->gen_dir.p) == 0);
    CHECK(rmdir(se->gen_dir.p) == 0);
}

static bool try_open(session_t *se, const char *store, const launch_t *l, reply_t *error)
{
    memset(se, 0, sizeof(*se));
    snprintf(se->store.p, sizeof(se->store.p), "%s", store);
    se->gen_dir = new_dir("gen");
    al_host_config_t cfg;
    al_host_config_init(&cfg);
    cfg.tick_ms = 16;
    cfg.gen_dir = se->gen_dir.p;
    cfg.so_path = l->cell ? fx(l->cell) : NULL;
    if (l->grants_set) {
        cfg.grants = l->grants;
        cfg.grant_count = l->grant_count;
        cfg.grants_set = true;
    }
    if (l->restore_on_fault) cfg.on_fault = AL_ON_FAULT_RESTORE;
    al_store_options_t o = {.dir = store, .restore = l->restore, .keep = l->keep};
    al_host_error_t err;
    al_host_error_init(&err);
    al_json_t j = {0};
    se->s = al_store_open(&o, &cfg, &err);
    if (se->s) {
        al_store_set_fault_hook(se->s, hook, NULL);
        se->h = al_host_create(&cfg, &j);
        if (se->h && al_store_attach(se->s, se->h, &err)) {
            if (l->unit) CHECK(al_ext_unit.post_create(se->h, &err));
            al_json_destroy(&j);
            return true;
        }
        if (se->h) al_host_destroy(se->h);
        se->h = NULL;
    }
    if (!al_json_data(&j)) {
        al_json_destroy(&j);
        CHECK(al_json_object_begin(&j) && al_json_key(&j, "ok") && al_json_bool(&j, false) &&
              al_json_key(&j, "error") && al_host_error_write(&j, &err) && al_json_object_end(&j));
    }
    reply_t r = parse_text(al_json_data(&j));
    al_json_destroy(&j);
    al_store_close(se->s);
    se->s = NULL;
    finish_gen_dir(se);
    if (!error) FAIL("opening %s failed: %s", store, r.text);
    *error = r;
    return false;
}

static void open_ok(session_t *se, const char *store, const launch_t *l)
{
    CHECK(try_open(se, store, l, NULL));
}

static reply_t open_fail(const char *store, const launch_t *l, const char *code)
{
    session_t se;
    reply_t r;
    if (try_open(&se, store, l, &r)) FAIL("opening %s succeeded, expected %s", store, code);
    expect_error(&r, code);
    return r;
}

static void close_session(session_t *se)
{
    al_host_destroy(se->h);
    al_store_close(se->s);
    finish_gen_dir(se);
}

/* As after kill -9: the journal keeps what was durable before shutdown began. */
static void crash_session(session_t *se)
{
    long long before = size_of(journal_of(se->store.p));
    close_session(se);
    CHECK(truncate(journal_of(se->store.p), before) == 0);
}

static reply_t report(const session_t *se)
{
    al_json_t j = {0};
    CHECK(al_json_object_begin(&j) && al_store_report(se->s, &j) && al_json_object_end(&j));
    reply_t r = parse_text(al_json_data(&j));
    al_json_destroy(&j);
    return r;
}

/* ---- 1. Layout, journal, restart from the store alone -------------------------------- */

static void test_create_and_reopen(void)
{
    path_t root = new_dir("create");
    path_t store;
    int n = snprintf(store.p, sizeof(store.p), "%.500s/a/b/store", root.p);
    CHECK(n > 0 && (size_t)n < sizeof(store.p));
    session_t se;
    open_ok(&se, store.p, &(launch_t){.cell = "cell_counter_v1"});
    reply_t r = report(&se);
    EXPECT(r, flag(&r, "store.new") && !flag(&r, "store.restored") && !flag(&r, "store.reinitialized"));
    EXPECT(r, is_str(&r, "store.dir", store.p) && num(&r, "store.commit_id") == 2 && num(&r, "store.gen") == 1);
    EXPECT(r, num(&r, "store.checkpoint.seq") == 2 && num(&r, "store.checkpoint.commit_id") == 2);
    EXPECT(r, num(&r, "store.checkpoint.tick") == 0 && is_str(&r, "store.checkpoint.path", ckpt(store.p, 2)));
    EXPECT(r, count(&r, "store.replayed") == 0 && count(&r, "store.warnings") == 0);
    drop(&r);
    CHECK(strcmp(al_store_dir(se.s), store.p) == 0);

    /* A reservation, then the root commit binding its result checkpoint; HEAD caches it. */
    CHECK(entries(store.p) == 5 && journal_count(store.p) == 2);
    r = journal_rec(store.p, 0);
    EXPECT(r, is_str(&r, "type", "reserve") && num(&r, "seq") == 1 && num(&r, "gen") == 1);
    drop(&r);
    char id[65];
    sha_file(fx("cell_counter_v1"), id);
    r = journal_rec(store.p, 1);
    EXPECT(r, is_str(&r, "type", "commit") && num(&r, "seq") == 2 && is_str(&r, "transition", "start"));
    EXPECT(r, is_null(&r, "parent") && is_null(&r, "target") && is_str(&r, "artifact", id));
    EXPECT(r, is_str(&r, "ir_hash", IR_C1) && is_null(&r, "base_ir_hash") &&
                  is_str(&r, "state_type_hash", HS_COUNTER));
    EXPECT(r, num(&r, "tick") == 0 && count(&r, "grants") == 0 && num(&r, "gen") == 1);
    EXPECT(r, size_of(ckpt(store.p, 2)) == num(&r, "checkpoint.bytes"));
    drop(&r);
    expect_head(store.p, 2);

    /* The exact private binary and its embedded manifest, IR and source. */
    const char *art = P("%s/artifacts/%s", store.p, id);
    CHECK(entries(art) == 4 && exists(P("%s/source.al", art)) && exists(P("%s/manifest.json", art)));
    char copy[65];
    sha_file(P("%s/cell.so", art), copy);
    CHECK(strcmp(copy, id) == 0);
    CHECK(mode_of(store.p) == 0700 && mode_of(art) == 0700 && mode_of(journal_of(store.p)) == 0600);
    CHECK(mode_of(ckpt(store.p, 2)) == 0600 && mode_of(P("%s/cell.so", art)) == 0600);

    /* Nothing changed since the root anchor: a clean stop writes no checkpoint. */
    close_session(&se);
    CHECK(journal_count(store.p) == 2);

    open_ok(&se, store.p, &(launch_t){.restore = true});
    r = report(&se);
    EXPECT(r, !flag(&r, "store.new") && flag(&r, "store.restored") && num(&r, "store.checkpoint.seq") == 2);
    EXPECT(r, num(&r, "store.gen") == 1 && num(&r, "store.tick") == 0 && count(&r, "store.replayed") == 0);
    drop(&r);
    r = call(se.h, "inspect", "{\"brief\":true}");
    EXPECT(r, ok(&r) && num(&r, "result.generation") == 1 && is_str(&r, "result.ir_hash", IR_C1));
    drop(&r);
    r = call(se.h, "history", NULL);
    EXPECT(r, ok(&r) && count(&r, "result.entries") == 1 && is_str(&r, "result.entries[0].kind", "start"));
    EXPECT(r, num(&r, "result.entries[0].commit_id") == 2 && is_null(&r, "result.entries[0].parent_commit"));
    EXPECT(r, is_str(&r, "result.entries[0].artifact_id", id) && is_str(&r, "result.entries[0].status", "active"));
    drop(&r);
    close_session(&se);
    CHECK(journal_count(store.p) == 2);
}

/* ---- 2. Result anchors: dirty and probation; only the newest bound file stays ---------- */

static void test_result_anchors(void)
{
    path_t store = new_dir("anchors");
    session_t se;
    open_ok(&se, store.p, &(launch_t){.cell = "cell_counter_v1"});

    /* Clean: no step since the parent commit and no probation: no result checkpoint. */
    CHECK(patch_ok(se.h, "cell_counter_v2", IR_C2, IR_C1, 0) == 2);
    reply_t c = commit_of(store.p, 2);
    EXPECT(c, num(&c, "seq") == 4 && num(&c, "parent") == 2 && is_null(&c, "checkpoint"));
    EXPECT(c, is_str(&c, "base_ir_hash", IR_C1) && !flag(&c, "migrated") && num(&c, "probation_ticks") == 0);
    drop(&c);
    expect_head(store.p, 4);

    /* Dirty: an ordinary step since the parent commit. */
    ticks(se.h, 2);
    CHECK(patch_ok(se.h, "cell_counter_v3", IR_C3, IR_C2, 0) == 3);
    c = commit_of(store.p, 3);
    EXPECT(c, num(&c, "seq") == 6 && num(&c, "parent") == 4 && num(&c, "tick") == 2);
    EXPECT(c, num(&c, "checkpoint.bytes") == size_of(ckpt(store.p, 6)));
    drop(&c);

    /* Probation: a code rollback that ran one probation step. */
    CHECK(rollback_ok(se.h, 2, "code", 1) == 4);
    c = commit_of(store.p, 4);
    EXPECT(c, is_str(&c, "transition", "rollback-code") && num(&c, "target") == 4 && num(&c, "parent") == 6);
    EXPECT(c, num(&c, "checkpoint.bytes") > 0 && num(&c, "probation_ticks") == 1 && num(&c, "tick") == 3);
    drop(&c);
    CHECK(state_i64(se.h, "count") == 6);
    /* Nothing older than the newest bound anchor is on a recovery path. */
    CHECK(entries(P("%s/checkpoints", store.p)) == 1 && exists(ckpt(store.p, 8)));

    crash_session(&se);
    open_ok(&se, store.p, &(launch_t){.restore = true});
    reply_t r = report(&se);
    EXPECT(r, num(&r, "store.checkpoint.seq") == 8 && count(&r, "store.replayed") == 0);
    EXPECT(r, num(&r, "store.gen") == 4 && num(&r, "store.tick") == 3 && num(&r, "store.commit_id") == 8);
    drop(&r);
    r = call(se.h, "inspect", "{\"brief\":true}");
    EXPECT(r, num(&r, "result.generation") == 4 && num(&r, "result.tick") == 3 && !flag(&r, "result.dirty"));
    EXPECT(r, is_str(&r, "result.ir_hash", IR_C2));
    drop(&r);
    CHECK(state_i64(se.h, "count") == 6);
    close_session(&se);
}

/* ---- 3. Lineage replay: P -> P migrations run once each ---------------------------------- */

static void test_replay(void)
{
    path_t store = new_dir("replay");
    session_t se;
    open_ok(&se, store.p, &(launch_t){.cell = "store_counter_two"});
    CHECK(state_i64(se.h, "count") == 2);
    CHECK(patch_ok(se.h, "store_counter_plus1", IR_S2, IR_S1, 0) == 2);
    CHECK(state_i64(se.h, "count") == 3);
    CHECK(patch_ok(se.h, "store_counter_times2", IR_S3, IR_S2, 0) == 3);
    CHECK(state_i64(se.h, "count") == 6);
    reply_t c = commit_of(store.p, 2);
    EXPECT(c, flag(&c, "migrated") && is_null(&c, "checkpoint") && num(&c, "seq") == 4);
    drop(&c);
    c = commit_of(store.p, 3);
    EXPECT(c, flag(&c, "migrated") && is_null(&c, "checkpoint") && num(&c, "seq") == 6 && num(&c, "parent") == 4);
    drop(&c);
    crash_session(&se);

    for (int round = 0; round < 2; round++) {
        open_ok(&se, store.p, &(launch_t){.restore = true});
        reply_t r = report(&se);
        EXPECT(r, flag(&r, "store.restored") && num(&r, "store.checkpoint.seq") == 2);
        EXPECT(r, count(&r, "store.replayed") == 2 && num(&r, "store.replayed[0]") == 4 &&
                      num(&r, "store.replayed[1]") == 6);
        drop(&r);
        CHECK(state_i64(se.h, "count") == 6 && al_host_generation(se.h) == 3);
        long long before = size_of(journal_of(store.p));
        close_session(&se);
        /* The journal reproduces this state exactly: no shutdown checkpoint. */
        CHECK(size_of(journal_of(store.p)) == before);
    }

    /* An optional checkpoint of the head: recovery starts there, and no migration runs twice. */
    open_ok(&se, store.p, &(launch_t){.restore = true});
    CHECK(checkpoint_ok(se.h, 0) == 7);
    reply_t r = journal_rec(store.p, -1);
    EXPECT(r, is_str(&r, "type", "checkpoint") && num(&r, "commit") == 6 && num(&r, "gen") == 3);
    EXPECT(r, is_str(&r, "reason", "request") && num(&r, "tick") == 0);
    drop(&r);
    crash_session(&se);
    open_ok(&se, store.p, &(launch_t){.restore = true});
    r = report(&se);
    EXPECT(r, num(&r, "store.checkpoint.seq") == 7 && count(&r, "store.replayed") == 0);
    drop(&r);
    CHECK(state_i64(se.h, "count") == 6);
    close_session(&se);
}

/* ---- 4. Rollbacks: code rollback carries state; A -> B -> A parentage --------------------- */

static void test_rollbacks(void)
{
    path_t store = new_dir("rollbacks");
    session_t se;
    open_ok(&se, store.p, &(launch_t){.cell = "store_counter_two"});
    patch_ok(se.h, "store_counter_plus1", IR_S2, IR_S1, 0);
    patch_ok(se.h, "store_counter_times2", IR_S3, IR_S2, 0);
    /* To a migration-bearing artifact: its hook does not run. */
    CHECK(rollback_ok(se.h, 2, "code", 0) == 4);
    CHECK(state_i64(se.h, "count") == 6);
    /* Back to the root's program: the parent is the active commit, the target supplies the artifact. */
    CHECK(rollback_ok(se.h, 1, "code", 0) == 5);
    CHECK(state_i64(se.h, "count") == 6);

    char a1[65], a2[65], a4[65], a5[65];
    commit_artifact(store.p, 1, a1);
    commit_artifact(store.p, 2, a2);
    commit_artifact(store.p, 4, a4);
    commit_artifact(store.p, 5, a5);
    CHECK(strcmp(a4, a2) == 0 && strcmp(a5, a1) == 0 && entries(P("%s/artifacts", store.p)) == 3);
    reply_t c = commit_of(store.p, 4);
    EXPECT(c, is_str(&c, "transition", "rollback-code") && num(&c, "target") == 4 && num(&c, "parent") == 6);
    EXPECT(c, is_null(&c, "checkpoint") && !flag(&c, "migrated") && num(&c, "seq") == 8);
    drop(&c);
    c = commit_of(store.p, 5);
    EXPECT(c, num(&c, "target") == 2 && num(&c, "parent") == 8 && is_str(&c, "ir_hash", IR_S1));
    drop(&c);
    crash_session(&se);

    open_ok(&se, store.p, &(launch_t){.restore = true});
    reply_t r = report(&se);
    EXPECT(r, num(&r, "store.checkpoint.seq") == 2 && count(&r, "store.replayed") == 4);
    EXPECT(r, num(&r, "store.replayed[2]") == 8 && num(&r, "store.replayed[3]") == 10);
    drop(&r);
    CHECK(state_i64(se.h, "count") == 6 && al_host_generation(se.h) == 5);
    r = call(se.h, "history", NULL);
    EXPECT(r, count(&r, "result.entries") == 5 && is_str(&r, "result.entries[3].kind", "rollback"));
    EXPECT(r, is_str(&r, "result.entries[3].mode", "code") && num(&r, "result.entries[3].target_gen") == 2);
    EXPECT(r, is_str(&r, "result.entries[3].status", "superseded") && num(&r, "result.entries[4].target_gen") == 1);
    EXPECT(r, is_str(&r, "result.entries[4].status", "active") && num(&r, "result.entries[4].parent_commit") == 8);
    EXPECT(r, num(&r, "result.entries[4].parent_gen") == 4 && is_str(&r, "result.entries[4].artifact_id", a1));
    drop(&r);
    close_session(&se);
}

/* ---- 5. Snapshot rollback across schemas binds its state ---------------------------------- */

static void test_snapshot_rollback(void)
{
    path_t store = new_dir("snapshot");
    session_t se;
    open_ok(&se, store.p, &(launch_t){.cell = "cell_flock_v1"});
    ticks(se.h, 2);
    char *gen1 = state_text(se.h);
    CHECK(patch_ok(se.h, "cell_flock_v2", IR_F2, IR_F1, 0) == 2);
    ticks(se.h, 1);
    CHECK(rollback_ok(se.h, 1, "snapshot", 0) == 3);
    char *rolled = state_text(se.h);
    CHECK(strcmp(rolled, gen1) == 0);
    reply_t c = commit_of(store.p, 3);
    EXPECT(c, is_str(&c, "transition", "rollback-snapshot") && num(&c, "target") == 2 && num(&c, "seq") == 6);
    EXPECT(c, is_str(&c, "state_type_hash", HS_FLOCK1) && num(&c, "discarded_ticks") == 1 && num(&c, "tick") == 2);
    EXPECT(c, num(&c, "checkpoint.bytes") == size_of(ckpt(store.p, 6)));
    drop(&c);
    crash_session(&se);

    open_ok(&se, store.p, &(launch_t){.restore = true});
    reply_t r = report(&se);
    EXPECT(r, num(&r, "store.checkpoint.seq") == 6 && count(&r, "store.replayed") == 0 && num(&r, "store.tick") == 2);
    drop(&r);
    char *restored = state_text(se.h);
    CHECK(strcmp(restored, gen1) == 0);
    r = call(se.h, "history", NULL);
    EXPECT(r, is_str(&r, "result.entries[2].mode", "snapshot") && num(&r, "result.entries[2].discarded_ticks") == 1);
    drop(&r);
    free(gen1);
    free(rolled);
    free(restored);
    close_session(&se);
}

/* ---- 6. exec: journaled, skipped on restore, and a mutation for the next commit ----------- */

static void test_exec(void)
{
    path_t store = new_dir("exec");
    session_t se;
    open_ok(&se, store.p, &(launch_t){.cell = "unit_cell_next", .unit = true});
    ticks(se.h, 4);
    reply_t r = exec_unit(se.h, "unit_exec");
    expect_ok(&r);
    drop(&r);
    CHECK(state_i64(se.h, "amount") == 12);
    r = journal_rec(store.p, 2);
    EXPECT(r, is_str(&r, "type", "exec") && num(&r, "seq") == 3 && num(&r, "gen") == 1 && num(&r, "tick") == 4);
    EXPECT(r, is_str(&r, "kind", "exec") && is_str(&r, "status", "applied") && is_str(&r, "source", UNIT_EXEC_SOURCE));
    drop(&r);
    crash_session(&se);

    /* Recovery cannot reproduce the exec: it is reported, not repeated. */
    open_ok(&se, store.p, &(launch_t){.restore = true, .unit = true});
    r = report(&se);
    EXPECT(r, num(&r, "store.checkpoint.seq") == 2 && num(&r, "store.tick") == 0);
    EXPECT(r, count(&r, "store.skipped_exec") == 1 && num(&r, "store.skipped_exec[0].seq") == 3);
    EXPECT(r, is_str(&r, "store.skipped_exec[0].source", UNIT_EXEC_SOURCE) && num(&r, "store.skipped_ticks") == 4);
    drop(&r);
    CHECK(state_i64(se.h, "amount") == 4);
    r = call(se.h, "history", NULL);
    EXPECT(r, count(&r, "result.entries") == 2 && is_str(&r, "result.entries[1].kind", "exec"));
    EXPECT(r, num(&r, "result.entries[1].seq") == 3 && is_str(&r, "result.entries[1].source", UNIT_EXEC_SOURCE));
    drop(&r);
    close_session(&se);
    CHECK(journal_count(store.p) == 3);

    /* An exec since the parent commit makes the next code transition bind its result. */
    path_t store2 = new_dir("exec-anchor");
    open_ok(&se, store2.p, &(launch_t){.cell = "unit_cell", .unit = true});
    CHECK(patch_ok(se.h, "unit_cell_next", UNIT_IR2, UNIT_IR1, 0) == 2);
    r = exec_unit(se.h, "unit_exec");
    expect_ok(&r);
    drop(&r);
    CHECK(al_host_dirty_since_parent(se.h) && state_i64(se.h, "amount") == 8);
    CHECK(rollback_ok(se.h, 1, "code", 0) == 3);
    reply_t c = commit_of(store2.p, 2);
    EXPECT(c, is_null(&c, "checkpoint"));
    drop(&c);
    c = commit_of(store2.p, 3);
    EXPECT(c, num(&c, "seq") == 7 && num(&c, "checkpoint.bytes") > 0);
    drop(&c);
    crash_session(&se);
    open_ok(&se, store2.p, &(launch_t){.restore = true, .unit = true});
    r = report(&se);
    EXPECT(r, num(&r, "store.checkpoint.seq") == 7 && count(&r, "store.skipped_exec") == 0);
    drop(&r);
    CHECK(state_i64(se.h, "amount") == 8);
    close_session(&se);
}

/* ---- 7. The publication table (DESIGN.md §7.8) --------------------------------------- */

static void uncertain_commit(const char *point, int mode, bool survives)
{
    path_t store = new_dir("uncertain");
    session_t se;
    open_ok(&se, store.p, &(launch_t){.cell = "cell_counter_v1"});
    disarm();
    arm(point, mode, 1); /* the reservation's append proceeds; the commit record's is uncertain */
    reply_t r = patch(se.h, "cell_counter_v2", IR_C2, IR_C1, 0);
    EXPECT(r, !ok(&r) && is_str(&r, "error.code", "E_STORE_WRITE") && flag(&r, "error.details.indeterminate"));
    drop(&r);
    CHECK(!armed_left());
    int status = -1;
    CHECK(al_host_should_exit(se.h, &status) && status == AL_HOST_EXIT_FAULT);
    r = call(se.h, "inspect", NULL);
    expect_error(&r, "E_SHUTTING_DOWN");
    drop(&r);
    close_session(&se); /* stopped: no shutdown checkpoint */
    CHECK(journal_count(store.p) == 4);
    if (!survives) drop_last_line(store.p);

    /* On reopen the commit wins only if its complete line survived. */
    open_ok(&se, store.p, &(launch_t){.restore = true});
    CHECK(al_host_generation(se.h) == (survives ? 2u : 1u));
    uint64_t next = survives ? patch_ok(se.h, "cell_counter_v3", IR_C3, IR_C2, 0)
                             : patch_ok(se.h, "cell_counter_v2", IR_C2, IR_C1, 0);
    CHECK(next == 3); /* numbering resumes above everything that survived */
    close_session(&se);
}

static void test_publication_faults(void)
{
    static const char *const before_append[] = {
        "artifact.write", "artifact.sync", "artifact.dirsync", "artifact.rename", "artifacts.dirsync",
        "checkpoint.write", "checkpoint.sync", "checkpoint.rename", "checkpoint.dirsync",
    };
    path_t store = new_dir("faults");
    session_t se;
    open_ok(&se, store.p, &(launch_t){.cell = "cell_counter_v1"});
    path_t ckp, artp;
    snprintf(ckp.p, sizeof(ckp.p), "%.500s/checkpoints", store.p);
    snprintf(artp.p, sizeof(artp.p), "%.500s/artifacts", store.p);
    const char *ckdir = ckp.p, *artdir = artp.p;

    /* A known failure of an object before the append vetoes the commit: the reserved
     * generation is consumed and nothing referenced becomes durable. */
    uint64_t vetoed = 0;
    for (size_t i = 0; i < sizeof(before_append) / sizeof(before_append[0]); i++) {
        for (int mode = AL_STORE_FAIL; mode <= AL_STORE_FAIL_AFTER; mode++) {
            disarm();
            arm(before_append[i], mode, 0);
            reply_t r = patch(se.h, "cell_counter_v2", IR_C2, IR_C1, 1);
            if (ok(&r) || !is_str(&r, "error.code", "E_STORE_WRITE"))
                FAIL("%s (mode %d) did not veto: %s", before_append[i], mode, r.text);
            drop(&r);
            if (armed_left()) FAIL("%s (mode %d) was never reached", before_append[i], mode);
            vetoed++;
            CHECK(al_host_generation(se.h) == 1);
            r = journal_rec(store.p, -1);
            EXPECT(r, is_str(&r, "type", "attempt") && is_str(&r, "status", "rolled_back"));
            EXPECT(r, num(&r, "gen") == (int64_t)(1 + vetoed));
            drop(&r);
            CHECK(!has_temporaries(ckdir) && !has_temporaries(artdir));
            CHECK(entries(ckdir) == 1); /* only the root's result checkpoint */
        }
    }
    /* The commit append itself: a known failure, then a torn write repaired at once. */
    disarm();
    arm("journal.append", AL_STORE_FAIL, 1);
    reply_t r = patch(se.h, "cell_counter_v2", IR_C2, IR_C1, 1);
    expect_error(&r, "E_STORE_WRITE");
    drop(&r);
    disarm();
    arm("journal.torn", AL_STORE_FAIL, 1);
    r = patch(se.h, "cell_counter_v2", IR_C2, IR_C1, 1);
    expect_error(&r, "E_STORE_WRITE");
    drop(&r);
    CHECK(!armed_left() && entries(ckdir) == 1);
    vetoed += 2;
    CHECK(records_where(store.p, "reserve", NULL, 0) == 1 + vetoed);
    CHECK(records_where(store.p, "commit", NULL, 0) == 1);

    /* The writer is healthy after a veto; numbering continues above every reservation. */
    CHECK(patch_ok(se.h, "cell_counter_v2", IR_C2, IR_C1, 1) == 2 + vetoed);
    int64_t s22 = commit_seq(store.p, 2 + vetoed);
    expect_head(store.p, s22);

    /* HEAD is a cache: its failure cannot undo the commit, and reopening rebuilds it. */
    disarm();
    arm("head.rename", AL_STORE_FAIL, 0);
    CHECK(patch_ok(se.h, "cell_counter_v3", IR_C3, IR_C2, 0) == 3 + vetoed);
    expect_head(store.p, s22);
    int64_t s23 = commit_seq(store.p, 3 + vetoed);
    disarm();
    close_session(&se);
    open_ok(&se, store.p, &(launch_t){.restore = true});
    r = report(&se);
    EXPECT(r, count(&r, "store.warnings") == 1 && is_str(&r, "store.warnings[0].kind", "head_rebuilt"));
    drop(&r);
    expect_head(store.p, s23);
    CHECK(al_host_generation(se.h) == 3 + vetoed);
    close_session(&se);

    /* An uncertain append or sync of the commit record: no reply, service stops; both
     * surviving prefixes recover consistently. */
    uncertain_commit("journal.append", AL_STORE_FAIL_AFTER, true);
    uncertain_commit("journal.append", AL_STORE_FAIL_AFTER, false);
    uncertain_commit("journal.sync", AL_STORE_FAIL, true);
    uncertain_commit("journal.sync", AL_STORE_FAIL, false);
    uncertain_commit("journal.sync", AL_STORE_FAIL_AFTER, true);

    /* An uncertain reservation: the attempt is refused and the writer stops. */
    path_t s2 = new_dir("uncertain-reserve");
    open_ok(&se, s2.p, &(launch_t){.cell = "cell_counter_v1"});
    disarm();
    arm("journal.append", AL_STORE_FAIL_AFTER, 0);
    r = patch(se.h, "cell_counter_v2", IR_C2, IR_C1, 0);
    expect_error(&r, "E_STORE_WRITE");
    drop(&r);
    r = patch(se.h, "cell_counter_v2", IR_C2, IR_C1, 0);
    EXPECT(r, !ok(&r) && is_str(&r, "error.code", "E_STORE_WRITE") && flag(&r, "error.details.writer_stopped"));
    drop(&r);
    r = call(se.h, "checkpoint", NULL);
    expect_error(&r, "E_STORE_WRITE");
    drop(&r);
    CHECK(al_host_generation(se.h) == 1);
    close_session(&se);
    CHECK(journal_count(s2.p) == 3);
    open_ok(&se, s2.p, &(launch_t){.restore = true});
    CHECK(patch_ok(se.h, "cell_counter_v2", IR_C2, IR_C1, 0) == 3); /* the surviving reservation counts */
    close_session(&se);

    /* A torn append whose repair fails: veto, and the writer stops until the next open. */
    path_t s3 = new_dir("torn-repair");
    open_ok(&se, s3.p, &(launch_t){.cell = "cell_counter_v1"});
    disarm();
    arm("journal.torn", AL_STORE_FAIL, 1);
    arm("journal.repair", AL_STORE_FAIL, 0);
    r = patch(se.h, "cell_counter_v2", IR_C2, IR_C1, 0);
    EXPECT(r, !ok(&r) && is_str(&r, "error.code", "E_STORE_WRITE") && at(&r, "error.details.indeterminate") == NULL);
    drop(&r);
    r = patch(se.h, "cell_counter_v2", IR_C2, IR_C1, 0);
    EXPECT(r, !ok(&r) && flag(&r, "error.details.writer_stopped"));
    drop(&r);
    close_session(&se);
    open_ok(&se, s3.p, &(launch_t){.restore = true});
    r = report(&se);
    EXPECT(r, is_str(&r, "store.warnings[0].kind", "torn_tail") && num(&r, "store.gen") == 1);
    drop(&r);
    close_session(&se);
    size_t n;
    char *text = slurp(journal_of(s3.p), &n);
    CHECK(n > 0 && text[n - 1] == '\n');
    free(text);

    /* A vetoed root commit fails startup; the next start succeeds. */
    path_t s4 = new_dir("root-veto");
    disarm();
    arm("checkpoint.write", AL_STORE_FAIL, 0);
    session_t failed;
    reply_t e;
    CHECK(!try_open(&failed, s4.p, &(launch_t){.cell = "cell_counter_v1"}, &e));
    expect_error(&e, "E_STORE_WRITE");
    drop(&e);
    CHECK(records_where(s4.p, "commit", NULL, 0) == 0 && entries(P("%s/checkpoints", s4.p)) == 0);
    disarm();
    open_ok(&se, s4.p, &(launch_t){.cell = "cell_counter_v1"});
    CHECK(records_where(s4.p, "commit", NULL, 0) == 1);
    close_session(&se);
    open_ok(&se, s4.p, &(launch_t){.restore = true});
    close_session(&se);

    /* A lost reply: the commit happened exactly once, and resending the request is stale. */
    path_t s5 = new_dir("lost-reply");
    open_ok(&se, s5.p, &(launch_t){.cell = "cell_counter_v1"});
    CHECK(patch_ok(se.h, "cell_counter_v2", IR_C2, IR_C1, 0) == 2);
    r = patch(se.h, "cell_counter_v2", IR_C2, IR_C1, 0);
    expect_error(&r, "E_PATCH_STALE_BASE");
    drop(&r);
    crash_session(&se);
    open_ok(&se, s5.p, &(launch_t){.restore = true});
    CHECK(al_host_generation(se.h) == 2 && records_where(s5.p, "commit", "gen", 2) == 1);
    close_session(&se);
}

/* ---- 8. Torn and corrupt journals ------------------------------------------------------ */

/* An uncertain root commit of a new store: the start fails, and on restart the commit
 * wins only if its complete line survived; otherwise the fresh start begins above the
 * surviving reservation. */
static void uncertain_root(const char *point, int mode, bool survives)
{
    path_t store = new_dir("uncertain-root");
    arm(point, mode, 1); /* the reservation's append proceeds; the root commit's is uncertain */
    reply_t r = open_fail(store.p, &(launch_t){.cell = "cell_counter_v1"}, "E_STORE_WRITE");
    drop(&r);
    CHECK(!armed_left());
    CHECK(journal_count(store.p) == 2);
    if (!survives) drop_last_line(store.p);

    session_t se;
    open_ok(&se, store.p, &(launch_t){.cell = "cell_counter_v1"});
    uint64_t root = survives ? 1 : 2;
    CHECK(al_host_generation(se.h) == root);
    CHECK(records_where(store.p, "reserve", "gen", 1) == 1);
    CHECK(records_where(store.p, "reserve", "gen", 2) == (survives ? 0u : 1u));
    CHECK(records_where(store.p, "commit", NULL, 0) == 1);
    r = commit_of(store.p, root);
    EXPECT(r, is_str(&r, "transition", "start") && is_null(&r, "parent"));
    drop(&r);
    CHECK(patch_ok(se.h, "cell_counter_v2", IR_C2, IR_C1, 0) == root + 1);
    close_session(&se);

    open_ok(&se, store.p, &(launch_t){.restore = true});
    CHECK(al_host_generation(se.h) == root + 1);
    close_session(&se);
}

/* A failed root commit of a new store leaves only its reservation: the next fresh
 * start begins above it (DESIGN.md §7.8), and its commit is still a root. */
static void test_root_commit_fault(void)
{
    path_t store = new_dir("root-fault");
    arm("journal.append", AL_STORE_FAIL, 1); /* skip the reservation, fail the commit */
    reply_t r = open_fail(store.p, &(launch_t){.cell = "cell_counter_v1"}, "E_STORE_WRITE");
    drop(&r);
    CHECK(!armed_left());
    CHECK(journal_count(store.p) == 1);
    CHECK(records_where(store.p, "reserve", "gen", 1) == 1);
    CHECK(records_where(store.p, "commit", NULL, 0) == 0);

    session_t se;
    open_ok(&se, store.p, &(launch_t){.cell = "cell_counter_v1"});
    CHECK(al_host_generation(se.h) == 2);
    CHECK(records_where(store.p, "reserve", "gen", 1) == 1);
    CHECK(records_where(store.p, "reserve", "gen", 2) == 1);
    r = commit_of(store.p, 2);
    EXPECT(r, is_str(&r, "transition", "start") && is_null(&r, "parent"));
    drop(&r);
    expect_head(store.p, commit_seq(store.p, 2));
    CHECK(patch_ok(se.h, "cell_counter_v2", IR_C2, IR_C1, 0) == 3);
    close_session(&se);

    open_ok(&se, store.p, &(launch_t){.restore = true});
    CHECK(al_host_generation(se.h) == 3);
    close_session(&se);

    uncertain_root("journal.append", AL_STORE_FAIL_AFTER, true);
    uncertain_root("journal.append", AL_STORE_FAIL_AFTER, false);
    uncertain_root("journal.sync", AL_STORE_FAIL, true);
    uncertain_root("journal.sync", AL_STORE_FAIL, false);
}

static void test_corrupt_journal(void)
{
    path_t store = new_dir("corrupt");
    session_t se;
    open_ok(&se, store.p, &(launch_t){.cell = "cell_counter_v1"});
    patch_ok(se.h, "cell_counter_v2", IR_C2, IR_C1, 0);
    close_session(&se); /* reserve, commit, reserve, commit, shutdown checkpoint */
    const char *journal = journal_of(store.p);
    size_t len;
    char *orig = slurp(journal, &len);
    CHECK(journal_count(store.p) == 5);

    /* An unterminated last line is ignored and repaired under the lock. */
    append_text(journal, "{\"seq\":6,\"ty");
    open_ok(&se, store.p, &(launch_t){.restore = true});
    reply_t r = report(&se);
    EXPECT(r, count(&r, "store.warnings") == 1 && is_str(&r, "store.warnings[0].kind", "torn_tail"));
    drop(&r);
    CHECK(size_of(journal) == (long long)len);
    close_session(&se);

    /* Malformed terminated records, non-increasing seq, broken parentage: E_STORE_CORRUPT. */
    static const char *const appended[] = {
        "{\"seq\":6}\n",
        "[1]\n",
        "not json\n",
        "\n",
        "{\"seq\":6,\"type\":\"bogus\",\"time\":1}\n",
        "{\"seq\":5,\"type\":\"reserve\",\"time\":1,\"gen\":3}\n",
        "{\"seq\":6,\"type\":\"checkpoint\",\"time\":1,\"commit\":2,\"gen\":1,\"tick\":0,\"bytes\":1,\"reason\":\"request\"}\n",
        "{\"seq\":6,\"type\":\"checkpoint\",\"time\":1,\"commit\":4,\"gen\":2,\"tick\":0,\"bytes\":1,\"reason\":\"why\"}\n",
    };
    for (size_t i = 0; i < sizeof(appended) / sizeof(appended[0]); i++) {
        spit(journal, orig, len);
        append_text(journal, appended[i]);
        r = open_fail(store.p, &(launch_t){.restore = true}, "E_STORE_CORRUPT");
        EXPECT(r, num(&r, "error.details.line") == 6 && num(&r, "error.details.offset") == (int64_t)len);
        drop(&r);
    }
    char *bad = strdup(orig), *p = strstr(bad, "\"parent\":2,");
    CHECK(bad && p && !strstr(p + 1, "\"parent\":2,"));
    p[9] = '1';
    spit(journal, bad, len);
    r = open_fail(store.p, &(launch_t){.restore = true}, "E_STORE_CORRUPT");
    EXPECT(r, num(&r, "error.details.line") == 4);
    drop(&r);
    free(bad);
    bad = strdup(orig);
    p = strstr(bad, "\"transition\":\"patch\"");
    CHECK(bad && p);
    memcpy(p + 14, "start", 5); /* a second start commit */
    spit(journal, bad, len);
    r = open_fail(store.p, &(launch_t){.restore = true}, "E_STORE_CORRUPT");
    drop(&r);
    free(bad);

    spit(journal, orig, len);
    open_ok(&se, store.p, &(launch_t){.restore = true});
    CHECK(al_host_generation(se.h) == 2);
    close_session(&se);
    free(orig);
}

/* ---- 9. Open errors: lock, mismatch, empty store, damaged head artifact, stale HEAD ------ */

static void test_open_errors(void)
{
    path_t empty = new_dir("empty");
    reply_t r = open_fail(empty.p, &(launch_t){0}, "E_TARGET_NOT_FOUND");
    drop(&r);
    CHECK(!exists(journal_of(empty.p)));
    r = open_fail(empty.p, &(launch_t){.cell = "cell_counter_v1", .restore = true}, "E_CHECKPOINT_LINEAGE_BROKEN");
    EXPECT(r, is_str(&r, "error.details.missing", "root"));
    drop(&r);

    path_t store = new_dir("errors");
    session_t se;
    open_ok(&se, store.p, &(launch_t){.cell = "cell_counter_v1"});
    r = open_fail(store.p, &(launch_t){.restore = true}, "E_STORE_LOCKED");
    EXPECT(r, is_str(&r, "error.details.store_dir", store.p));
    drop(&r);
    close_session(&se);

    r = open_fail(store.p, &(launch_t){.cell = "cell_counter_v2"}, "E_STORE_MISMATCH");
    EXPECT(r, is_str(&r, "error.details.store_ir_hash", IR_C1) && is_str(&r, "error.details.ir_hash", IR_C2));
    drop(&r);
    static const char *const clock[] = {"clock"};
    r = open_fail(store.p, &(launch_t){.cell = "cell_counter_v1", .grants = clock, .grant_count = 1, .grants_set = true},
                  "E_STORE_MISMATCH");
    drop(&r);
    open_ok(&se, store.p, &(launch_t){.cell = "cell_counter_v1", .restore = true, .grants_set = true});
    close_session(&se);

    /* A garbage HEAD is rebuilt from the journal. */
    spit(P("%s/HEAD", store.p), "garbage", 7);
    open_ok(&se, store.p, &(launch_t){.restore = true});
    r = report(&se);
    EXPECT(r, is_str(&r, "store.warnings[0].kind", "head_rebuilt"));
    drop(&r);
    close_session(&se);
    expect_head(store.p, 2);

    /* The head artifact is verified against its digest before anything runs. */
    char id[65];
    commit_artifact(store.p, 1, id);
    const char *so = P("%s/artifacts/%s/cell.so", store.p, id);
    flip_byte(so, 100);
    r = open_fail(store.p, &(launch_t){.restore = true}, "E_CHECKPOINT_LINEAGE_BROKEN");
    EXPECT(r, is_str(&r, "error.details.missing", "artifact") && is_str(&r, "error.details.artifact_id", id));
    drop(&r);
    CHECK(unlink(P("%s/artifacts/%s/cell.so", store.p, id)) == 0);
    r = open_fail(store.p, &(launch_t){0}, "E_CHECKPOINT_LINEAGE_BROKEN");
    drop(&r);
}

/* ---- 10. Broken lineage, and restart without --restore ---------------------------------- */

static void test_lineage_broken(void)
{
    path_t store = new_dir("broken");
    session_t se;
    open_ok(&se, store.p, &(launch_t){.cell = "store_counter_two"});
    patch_ok(se.h, "store_counter_plus1", IR_S2, IR_S1, 0);
    patch_ok(se.h, "store_counter_times2", IR_S3, IR_S2, 0);
    crash_session(&se);
    char id[65];
    commit_artifact(store.p, 2, id);
    remove_tree(P("%s/artifacts/%s", store.p, id));
    reply_t r = open_fail(store.p, &(launch_t){.restore = true}, "E_CHECKPOINT_LINEAGE_BROKEN");
    EXPECT(r, num(&r, "error.details.commit_id") == 4 && is_str(&r, "error.details.missing", "artifact"));
    drop(&r);

    /* Without --restore only the head artifact is needed: init runs on the same commit and
     * its state is anchored before any work. */
    open_ok(&se, store.p, &(launch_t){0});
    r = report(&se);
    EXPECT(r, flag(&r, "store.reinitialized") && !flag(&r, "store.restored") && num(&r, "store.gen") == 3);
    EXPECT(r, num(&r, "store.checkpoint.seq") == 7 && num(&r, "store.tick") == 0);
    drop(&r);
    r = journal_rec(store.p, -1);
    EXPECT(r, is_str(&r, "reason", "restart") && num(&r, "commit") == 6 && num(&r, "tick") == 0);
    drop(&r);
    CHECK(state_i64(se.h, "count") == 2 && al_host_dirty_since_parent(se.h));
    close_session(&se);
    open_ok(&se, store.p, &(launch_t){.restore = true});
    r = report(&se);
    EXPECT(r, num(&r, "store.checkpoint.seq") == 7 && count(&r, "store.replayed") == 0);
    drop(&r);
    CHECK(state_i64(se.h, "count") == 2);
    close_session(&se);
}

/* ---- 11. A bad optional checkpoint falls back; a bad required anchor is fatal ----------- */

static void test_checkpoint_fallback(void)
{
    path_t store = new_dir("fallback");
    session_t se;
    open_ok(&se, store.p, &(launch_t){.cell = "cell_counter_v1"});
    ticks(se.h, 1);
    CHECK(checkpoint_ok(se.h, 1) == 3);
    ticks(se.h, 1);
    CHECK(checkpoint_ok(se.h, 2) == 4);
    crash_session(&se);

    flip_byte(ckpt(store.p, 4), -1); /* payload/CRC */
    open_ok(&se, store.p, &(launch_t){.restore = true});
    reply_t r = report(&se);
    EXPECT(r, num(&r, "store.checkpoint.seq") == 3 && num(&r, "store.tick") == 1);
    EXPECT(r, count(&r, "store.warnings") == 1 && is_str(&r, "store.warnings[0].kind", "checkpoint_skipped"));
    EXPECT(r, is_str(&r, "store.warnings[0].code", "E_CHECKPOINT_INVALID") && num(&r, "store.warnings[0].seq") == 4);
    drop(&r);
    CHECK(state_i64(se.h, "count") == 1);
    close_session(&se);
    CHECK(journal_count(store.p) == 4);

    flip_byte(ckpt(store.p, 3), 0); /* header */
    open_ok(&se, store.p, &(launch_t){.restore = true});
    r = report(&se);
    EXPECT(r, num(&r, "store.checkpoint.seq") == 2 && num(&r, "store.tick") == 0 && count(&r, "store.warnings") == 2);
    EXPECT(r, num(&r, "store.warnings[0].seq") == 4 && num(&r, "store.warnings[1].seq") == 3);
    drop(&r);
    CHECK(state_i64(se.h, "count") == 0);
    close_session(&se);

    CHECK(truncate(ckpt(store.p, 2), 10) == 0); /* the root's required anchor */
    r = open_fail(store.p, &(launch_t){.restore = true}, "E_CHECKPOINT_LINEAGE_BROKEN");
    EXPECT(r, is_str(&r, "error.details.missing", "checkpoint") && num(&r, "error.details.checkpoint") == 2);
    drop(&r);

    open_ok(&se, store.p, &(launch_t){0});
    r = report(&se);
    EXPECT(r, flag(&r, "store.reinitialized") && num(&r, "store.checkpoint.seq") == 5);
    drop(&r);
    close_session(&se);
    open_ok(&se, store.p, &(launch_t){.restore = true});
    r = report(&se);
    EXPECT(r, num(&r, "store.checkpoint.seq") == 5 && count(&r, "store.warnings") == 0);
    drop(&r);
    close_session(&se);
}

/* ---- 12. Retention: newest bound anchor, restart anchors, newest K optional ones -------- */

static void expect_files(const char *store, const uint64_t *seqs, size_t n)
{
    CHECK(entries(P("%s/checkpoints", store)) == n);
    for (size_t i = 0; i < n; i++)
        if (!exists(ckpt(store, seqs[i]))) FAIL("checkpoint %llu is missing", (unsigned long long)seqs[i]);
}

static void test_retention(void)
{
    path_t store = new_dir("retention");
    session_t se;
    open_ok(&se, store.p, &(launch_t){.cell = "cell_counter_v1", .keep = 2});
    for (uint64_t t = 1; t <= 4; t++) {
        ticks(se.h, 1);
        CHECK(checkpoint_ok(se.h, t) == t + 2);
    }
    expect_files(store.p, (const uint64_t[]){2, 5, 6}, 3);
    close_session(&se);

    open_ok(&se, store.p, &(launch_t){.keep = 2}); /* restart anchor 7, kept regardless of K */
    expect_files(store.p, (const uint64_t[]){2, 5, 6, 7}, 4);
    ticks(se.h, 1);
    CHECK(checkpoint_ok(se.h, 1) == 8);
    ticks(se.h, 1);
    CHECK(checkpoint_ok(se.h, 2) == 9);
    expect_files(store.p, (const uint64_t[]){2, 7, 8, 9}, 4);
    reply_t r = journal_rec(store.p, 2);
    EXPECT(r, num(&r, "seq") == 3); /* retired files keep their records */
    drop(&r);

    /* A bound result checkpoint makes every older anchor unnecessary. */
    CHECK(patch_ok(se.h, "cell_counter_v2", IR_C2, IR_C1, 0) == 2);
    expect_files(store.p, (const uint64_t[]){11}, 1);
    crash_session(&se);
    open_ok(&se, store.p, &(launch_t){.restore = true});
    r = report(&se);
    EXPECT(r, num(&r, "store.checkpoint.seq") == 11 && num(&r, "store.tick") == 2);
    drop(&r);
    close_session(&se);
}

/* ---- 13. Restore twice: same state, generations, seq and grants; then one more commit ---- */

static void test_restore_twice(void)
{
    static const char *const clock[] = {"clock"};
    path_t store = new_dir("twice");
    session_t se;
    open_ok(&se, store.p, &(launch_t){.cell = "cell_counter_v1", .grants = clock, .grant_count = 1, .grants_set = true});
    ticks(se.h, 2);
    CHECK(patch_ok(se.h, "cell_counter_v2", IR_C2, IR_C1, 0) == 2);
    /* A failed attempt after its reservation consumes generation 3. */
    disarm();
    arm("journal.append", AL_STORE_FAIL, 1);
    reply_t r = patch(se.h, "cell_counter_v3", IR_C3, IR_C2, 0);
    expect_error(&r, "E_STORE_WRITE");
    drop(&r);
    ticks(se.h, 1);
    close_session(&se); /* shutdown checkpoint at tick 3 */
    size_t len0;
    char *j0 = slurp(journal_of(store.p), &len0);

    for (int round = 0; round < 2; round++) {
        /* The stored grants apply; an equal launch set is accepted. */
        if (round == 0) open_ok(&se, store.p, &(launch_t){.restore = true});
        else open_ok(&se, store.p, &(launch_t){.restore = true, .grants = clock, .grant_count = 1, .grants_set = true});
        r = report(&se);
        EXPECT(r, num(&r, "store.gen") == 2 && num(&r, "store.tick") == 3 && num(&r, "store.checkpoint.seq") == 7);
        drop(&r);
        r = call(se.h, "inspect", "{\"brief\":true}");
        EXPECT(r, num(&r, "result.generation") == 2 && num(&r, "result.tick") == 3);
        EXPECT(r, count(&r, "result.caps.granted") == 1 && is_str(&r, "result.caps.granted[0]", "clock"));
        drop(&r);
        CHECK(state_i64(se.h, "count") == 4);
        close_session(&se);
        size_t len;
        char *j = slurp(journal_of(store.p), &len);
        CHECK(len == len0 && memcmp(j, j0, len) == 0);
        free(j);
    }

    /* One later commit: numbering skips the consumed reservation, the parent is the active
     * commit, and restoring from a standalone anchor counts as a mutation since the parent. */
    open_ok(&se, store.p, &(launch_t){.restore = true});
    CHECK(patch_ok(se.h, "cell_counter_v3", IR_C3, IR_C2, 0) == 4);
    reply_t c = commit_of(store.p, 4);
    EXPECT(c, num(&c, "seq") == 9 && num(&c, "parent") == 4 && num(&c, "tick") == 3);
    EXPECT(c, num(&c, "checkpoint.bytes") > 0 && count(&c, "grants") == 1 && is_str(&c, "grants[0]", "clock"));
    drop(&c);
    r = call(se.h, "history", NULL);
    EXPECT(r, count(&r, "result.entries") == 4 && is_str(&r, "result.entries[2].status", "rolled_back"));
    EXPECT(r, num(&r, "result.entries[2].gen") == 3 && is_str(&r, "result.entries[3].status", "active"));
    EXPECT(r, num(&r, "result.entries[3].parent_gen") == 2);
    drop(&r);
    /* Older generations are not retained across a restart (DESIGN.md §7.6). */
    r = rollback(se.h, 1, "code", 0);
    expect_error(&r, "E_ROLLBACK_UNAVAILABLE");
    drop(&r);
    close_session(&se);
    free(j0);
}

/* ---- 14. On-fault restore without a retained snapshot ---------------------------------- */

static void test_fault_restore(void)
{
    path_t store = new_dir("fault-restore");
    session_t se;
    open_ok(&se, store.p, &(launch_t){.cell = "unit_cell", .restore_on_fault = true});
    ticks(se.h, 5);
    CHECK(checkpoint_ok(se.h, 5) == 3);
    ticks(se.h, 8);
    CHECK(state_i64(se.h, "amount") == 17 && al_host_tick_count(se.h) == 13);
    ticks(se.h, 1); /* the step traps at 17 */
    CHECK(al_host_status(se.h) == AL_HOST_RUNNING && state_i64(se.h, "amount") == 9);
    CHECK(al_host_tick_count(se.h) == 13);
    reply_t r = journal_rec(store.p, -1);
    EXPECT(r, is_str(&r, "reason", "fault-restore") && num(&r, "tick") == 13 && num(&r, "seq") == 4);
    drop(&r);
    crash_session(&se);
    open_ok(&se, store.p, &(launch_t){.restore = true});
    r = report(&se);
    EXPECT(r, num(&r, "store.checkpoint.seq") == 4 && num(&r, "store.tick") == 13);
    drop(&r);
    CHECK(state_i64(se.h, "amount") == 9);
    close_session(&se);

    /* Parking on a fault journals it (not as history), and the parked state is anchored at
     * shutdown. */
    path_t parked = new_dir("fault-park");
    open_ok(&se, parked.p, &(launch_t){.cell = "unit_cell"});
    ticks(se.h, 14);
    CHECK(al_host_status(se.h) == AL_HOST_PARKED && al_host_tick_count(se.h) == 13);
    r = journal_rec(parked.p, -1);
    EXPECT(r, is_str(&r, "type", "fault") && num(&r, "seq") == 3 && num(&r, "gen") == 1 && num(&r, "tick") == 13);
    EXPECT(r, al_json_kind(at(&r, "fault")) == AL_JSON_OBJECT);
    drop(&r);
    r = call(se.h, "history", NULL);
    EXPECT(r, count(&r, "result.entries") == 1);
    drop(&r);
    close_session(&se);
    r = journal_rec(parked.p, -1);
    EXPECT(r, is_str(&r, "reason", "shutdown") && num(&r, "tick") == 13 && num(&r, "seq") == 4);
    drop(&r);
}

/* ---- 15. The agentlang-host extension (last: its options are process-wide) -------------- */

static void test_extension(void)
{
    path_t gen = new_dir("gen");
    al_host_config_t cfg;
    al_host_config_init(&cfg);
    cfg.tick_ms = 16;
    cfg.so_path = fx("cell_counter_v1");
    cfg.gen_dir = gen.p;
    al_host_error_t err;
    al_host_error_init(&err);

    /* Without --store the checkpoint method exists and refuses. */
    CHECK(al_ext_store.pre_create(&cfg, &err));
    al_json_t j = {0};
    al_host_t *h = al_host_create(&cfg, &j);
    CHECK(h);
    al_json_destroy(&j);
    CHECK(al_ext_store.post_create(h, &err));
    reply_t r = call(h, "checkpoint", NULL);
    expect_error(&r, "E_NO_STORE");
    drop(&r);
    al_json_t ready = {0};
    CHECK(al_json_object_begin(&ready) && al_ext_store.ready(&ready) && al_json_object_end(&ready));
    CHECK(strcmp(al_json_data(&ready), "{}") == 0);
    al_json_destroy(&ready);
    al_host_destroy(h);

    CHECK(al_ext_store.parse_flag("--store=", NULL) == -1);
    CHECK(al_ext_store.parse_flag("--checkpoint-every", "x") == -1);
    CHECK(al_ext_store.parse_flag("--checkpoint-every", NULL) == -1);
    CHECK(al_ext_store.parse_flag("--paused", NULL) == 0);
    CHECK(al_ext_store.parse_flag("--checkpoint-every", "3") == 2);
    al_host_error_init(&err);
    CHECK(!al_ext_store.pre_create(&cfg, &err) && strcmp(err.code, "E_USAGE") == 0);

    path_t store = new_dir("ext");
    CHECK(al_ext_store.parse_flag("--store", fx("cell_counter_v1")) == 1); /* the cell, not a directory */
    CHECK(al_ext_store.parse_flag("--store", "--paused") == 1);
    CHECK(al_ext_store.parse_flag(P("--store=%s/elsewhere", store.p), NULL) == 1);
    CHECK(al_ext_store.parse_flag("--store", store.p) == 2);
    al_host_error_init(&err);
    CHECK(al_ext_store.pre_create(&cfg, &err));
    CHECK(cfg.store.commit && cfg.store_dir && strcmp(cfg.store_dir, store.p) == 0);
    j = (al_json_t){0};
    h = al_host_create(&cfg, &j);
    CHECK(h);
    al_json_destroy(&j);
    CHECK(al_ext_store.post_create(h, &err));
    ready = (al_json_t){0};
    CHECK(al_json_object_begin(&ready) && al_ext_store.ready(&ready) && al_json_object_end(&ready));
    r = parse_text(al_json_data(&ready));
    EXPECT(r, flag(&r, "store.new") && is_str(&r, "store.dir", store.p));
    drop(&r);
    al_json_destroy(&ready);

    /* --checkpoint-every 3: anchors at ticks 3 and 6, then the shutdown checkpoint. */
    for (int i = 0; i < 7; i++) {
        al_host_tick(h);
        al_ext_store.tick(h);
    }
    r = journal_rec(store.p, 2);
    EXPECT(r, is_str(&r, "reason", "periodic") && num(&r, "tick") == 3);
    drop(&r);
    r = journal_rec(store.p, 3);
    EXPECT(r, is_str(&r, "reason", "periodic") && num(&r, "tick") == 6);
    drop(&r);
    al_host_destroy(h);
    r = journal_rec(store.p, -1);
    EXPECT(r, is_str(&r, "reason", "shutdown") && num(&r, "tick") == 7 && num(&r, "seq") == 5);
    drop(&r);
    CHECK(entries(gen.p) == 0);
    /* The store stays open (and locked) until the process exits. */
    r = open_fail(store.p, &(launch_t){.restore = true}, "E_STORE_LOCKED");
    drop(&r);
}

/* ---- Main ------------------------------------------------------------------------- */

/* ---- Coverage gaps of DESIGN.md §7.8, part A (store.identity, store.preappend,
 *          store.torn-corrupt, store.uncertain, store.after-sync) ---------------------- */

/* A copy of a pooled path that outlives the P() rotation. */
static path_t keep_path(const char *p)
{
    path_t k;
    int n = snprintf(k.p, sizeof(k.p), "%s", p);
    CHECK(n > 0 && (size_t)n < sizeof(k.p));
    return k;
}

static bool same_bytes(const char *path, const char *data, size_t len)
{
    size_t n;
    char *b = slurp(path, &n);
    bool same = n == len && memcmp(b, data, len) == 0;
    free(b);
    return same;
}

static void copy_path(const char *from, const char *to)
{
    size_t n;
    char *b = slurp(from, &n);
    spit(to, b, n);
    free(b);
}

static bool has_warning(const reply_t *r, const char *kind)
{
    const al_json_value_t *w = at(r, "store.warnings");
    for (const al_json_value_t *c = al_json_first(w); c; c = al_json_next(w, c)) {
        const char *k = al_json_get_string(&r->doc, jpath(&r->doc, c, "kind"), NULL);
        if (k && strcmp(k, kind) == 0) return true;
    }
    return false;
}

static size_t granted_count(al_host_t *h, const char *want)
{
    reply_t r = call(h, "inspect", NULL);
    expect_ok(&r);
    size_t n = count(&r, "result.caps.granted");
    if (want) EXPECT(r, n == 1 && is_str(&r, "result.caps.granted[0]", want));
    drop(&r);
    return n;
}

/* store.identity: (a) a damaged referenced object is neither replaced nor accepted;
 * an unreferenced leftover is replaced by a correct copy. (b) Two P -> P repairs under
 * one program hash are distinct artifacts. */
static void test_store_identity(void)
{
    /* (a.1) The referenced root artifact is damaged before a code rollback would reuse it. */
    path_t store = new_dir("identity");
    session_t se;
    open_ok(&se, store.p, &(launch_t){.cell = "cell_counter_v1"});
    CHECK(patch_ok(se.h, "cell_counter_v2", IR_C2, IR_C1, 0) == 2);
    char a1[65];
    commit_artifact(store.p, 1, a1);
    static const char *const damaged[] = {"cell.so", "manifest.json"};
    for (size_t i = 0; i < sizeof(damaged) / sizeof(damaged[0]); i++) {
        path_t f = keep_path(P("%s/artifacts/%s/%s", store.p, a1, damaged[i]));
        flip_byte(f.p, 10);
        size_t n;
        char *before = slurp(f.p, &n);
        size_t commits = records_where(store.p, "commit", NULL, 0);
        reply_t r = rollback(se.h, 1, "code", 0);
        if (ok(&r) || !is_str(&r, "error.code", "E_STORE_CORRUPT"))
            FAIL("identity.referenced(%s): damaged artifact accepted: %s", damaged[i], r.text);
        drop(&r);
        CHECK(al_host_generation(se.h) == 2 && state_i64(se.h, "count") == 0);
        if (!same_bytes(f.p, before, n)) FAIL("identity.referenced(%s): the stored object was rewritten", damaged[i]);
        CHECK(records_where(store.p, "commit", NULL, 0) == commits);
        CHECK(entries(P("%s/artifacts", store.p)) == 2 && !has_temporaries(P("%s/artifacts", store.p)));
        free(before);
        flip_byte(f.p, 10); /* undo */
    }
    /* Intact again: the rollback reuses the same object. */
    uint64_t g = rollback_ok(se.h, 1, "code", 0);
    char ag[65];
    commit_artifact(store.p, g, ag);
    CHECK(strcmp(ag, a1) == 0 && entries(P("%s/artifacts", store.p)) == 2);
    close_session(&se);

    /* (a.2) An unreferenced leftover under the digest of the next artifact is replaced. */
    path_t s2 = new_dir("identity-leftover");
    open_ok(&se, s2.p, &(launch_t){.cell = "cell_counter_v1"});
    char id2[65];
    sha_file(fx("cell_counter_v2"), id2);
    path_t left = keep_path(P("%s/artifacts/%s", s2.p, id2));
    CHECK(mkdir(left.p, 0700) == 0);
    spit(P("%s/cell.so", left.p), "not an elf", 10);
    spit(P("%s/stray", left.p), "x", 1);
    CHECK(patch_ok(se.h, "cell_counter_v2", IR_C2, IR_C1, 0) == 2);
    char got[65], stored[65];
    commit_artifact(s2.p, 2, got);
    sha_file(P("%s/cell.so", left.p), stored);
    if (strcmp(got, id2) != 0 || strcmp(stored, id2) != 0) FAIL("identity.leftover: not replaced by a correct copy");
    CHECK(!exists(P("%s/stray", left.p)) && entries(left.p) == 4);
    close_session(&se);
    open_ok(&se, s2.p, &(launch_t){.restore = true});
    CHECK(al_host_generation(se.h) == 2);
    close_session(&se);

    /* (b) Two distinct P -> P repairs (same ir_hash and base_ir_hash, different bytes),
     * then the first repair again: three commits, two repair artifacts, one reused. */
    path_t s3 = new_dir("identity-repairs");
    open_ok(&se, s3.p, &(launch_t){.cell = "cell_counter_v1"});
    CHECK(patch_ok(se.h, "cell_counter_repair", IR_C1, IR_C1, 0) == 2);
    CHECK(patch_ok(se.h, "store_counter_repair_x2", IR_C1, IR_C1, 0) == 3);
    CHECK(patch_ok(se.h, "cell_counter_repair", IR_C1, IR_C1, 0) == 4);
    CHECK(state_i64(se.h, "count") == 300);
    char r1[65], r2[65], r3[65], r4[65], want2[65], want3[65];
    commit_artifact(s3.p, 1, r1);
    commit_artifact(s3.p, 2, r2);
    commit_artifact(s3.p, 3, r3);
    commit_artifact(s3.p, 4, r4);
    sha_file(fx("cell_counter_repair"), want2);
    sha_file(fx("store_counter_repair_x2"), want3);
    if (strcmp(r2, r3) == 0) FAIL("identity.repairs: two P -> P repairs share an artifact id");
    CHECK(strcmp(r2, want2) == 0 && strcmp(r3, want3) == 0 && strcmp(r1, r2) != 0 && strcmp(r1, r3) != 0);
    CHECK(strcmp(r4, r2) == 0 && entries(P("%s/artifacts", s3.p)) == 3);
    for (uint64_t gen = 2; gen <= 4; gen++) {
        reply_t c = commit_of(s3.p, gen);
        EXPECT(c, is_str(&c, "ir_hash", IR_C1) && is_str(&c, "base_ir_hash", IR_C1) && flag(&c, "migrated"));
        EXPECT(c, num(&c, "parent") == commit_seq(s3.p, gen - 1));
        drop(&c);
    }
    crash_session(&se);
    open_ok(&se, s3.p, &(launch_t){.restore = true});
    reply_t r = report(&se);
    EXPECT(r, count(&r, "store.replayed") == 3 && num(&r, "store.checkpoint.seq") == 2);
    drop(&r);
    CHECK(state_i64(se.h, "count") == 300 && al_host_generation(se.h) == 4);
    r = call(se.h, "history", NULL);
    EXPECT(r, is_str(&r, "result.entries[1].artifact_id", r2) && is_str(&r, "result.entries[2].artifact_id", r3));
    EXPECT(r, is_str(&r, "result.entries[3].artifact_id", r2));
    EXPECT(r, num(&r, "result.entries[1].commit_id") != num(&r, "result.entries[3].commit_id"));
    drop(&r);
    close_session(&se);
}

/* Store-only opens with a hook installed before any directory exists. */
typedef struct dirsyncs {
    unsigned mkdir, subdir;
} dirsyncs_t;

static int dirsync_hook(void *user, const char *point)
{
    dirsyncs_t *c = user;
    if (strcmp(point, "store.mkdir.dirsync") == 0) c->mkdir++;
    if (strcmp(point, "store.subdir.dirsync") == 0) c->subdir++;
    return hook(NULL, point);
}

static bool open_store_only(const char *store, dirsyncs_t *c, const char **code)
{
    path_t gen = new_dir("gen");
    al_host_config_t cfg;
    al_host_config_init(&cfg);
    cfg.gen_dir = gen.p;
    cfg.so_path = fx("cell_counter_v1");
    al_store_options_t o = {.dir = store, .fault_fn = dirsync_hook, .fault_user = c};
    al_host_error_t err;
    al_host_error_init(&err);
    al_store_t *s = al_store_open(&o, &cfg, &err);
    static char last[64];
    snprintf(last, sizeof(last), "%s", s ? "" : err.code ? err.code : "?");
    if (code) *code = last;
    al_store_close(s);
    CHECK(rmdir(gen.p) == 0);
    return s != NULL;
}

/* store.preappend: (a) staged but unreferenced objects are ignored; (b) the sync of a
 * newly created directory entry fails the open and a retry syncs it; (c) a known
 * pre-append failure leaves the live state and grants untouched. */
static void test_store_preappend(void)
{
    /* (a) An orphan checkpoint (its record lost) and a later vetoed commit's artifact. */
    path_t store = new_dir("preappend");
    session_t se;
    open_ok(&se, store.p, &(launch_t){.cell = "cell_counter_v1"});
    ticks(se.h, 1);
    CHECK(checkpoint_ok(se.h, 1) == 3);
    crash_session(&se);
    drop_last_line(store.p); /* 3.alstate is complete, synced and unreferenced */
    copy_path(ckpt(store.p, 3), ckpt(store.p, 50));
    open_ok(&se, store.p, &(launch_t){.restore = true});
    reply_t r = report(&se);
    EXPECT(r, num(&r, "store.checkpoint.seq") == 2 && num(&r, "store.tick") == 0 && num(&r, "store.gen") == 1);
    drop(&r);
    CHECK(state_i64(se.h, "count") == 0);
    disarm();
    arm("journal.append", AL_STORE_FAIL, 1); /* the reservation proceeds; the commit fails */
    r = patch(se.h, "cell_counter_v2", IR_C2, IR_C1, 1);
    expect_error(&r, "E_STORE_WRITE");
    drop(&r);
    CHECK(!armed_left());
    char id2[65];
    sha_file(fx("cell_counter_v2"), id2);
    path_t art2 = keep_path(P("%s/artifacts/%s", store.p, id2));
    if (!exists(art2.p)) FAIL("preappend.unreferenced: the vetoed commit's artifact was not staged");
    CHECK(records_where(store.p, "commit", NULL, 0) == 1);
    crash_session(&se);
    open_ok(&se, store.p, &(launch_t){.restore = true});
    r = report(&se);
    EXPECT(r, num(&r, "store.checkpoint.seq") == 2 && num(&r, "store.gen") == 1 && num(&r, "store.commit_id") == 2);
    drop(&r);
    expect_head(store.p, 2);
    CHECK(state_i64(se.h, "count") == 0 && al_host_generation(se.h) == 1);
    /* The unreferenced artifact is verified, then reused; numbering skips the reservation. */
    CHECK(patch_ok(se.h, "cell_counter_v2", IR_C2, IR_C1, 0) == 3);
    char got[65];
    commit_artifact(store.p, 3, got);
    CHECK(strcmp(got, id2) == 0);
    close_session(&se);

    /* (b.1) store.mkdir.dirsync: the parent of each created store directory. */
    for (int mode = AL_STORE_FAIL; mode <= AL_STORE_FAIL_AFTER; mode++) {
        for (unsigned skip = 0; skip < 3; skip++) {
            path_t root = new_dir("preappend-mkdir");
            path_t dir = keep_path(P("%s/a/b/store", root.p));
            static const char *const level[] = {"a", "a/b", "a/b/store"};
            disarm();
            arm("store.mkdir.dirsync", mode, skip);
            dirsyncs_t c = {0};
            const char *code;
            if (open_store_only(dir.p, &c, &code) || strcmp(code, "E_STORE_WRITE") != 0)
                FAIL("preappend.mkdir(mode %d, skip %u): open did not fail with E_STORE_WRITE (%s)", mode, skip, code);
            CHECK(!armed_left() && c.mkdir == skip + 1 && c.subdir == 0);
            CHECK(!exists(P("%s/%s", root.p, level[skip])));
            disarm();
            c = (dirsyncs_t){0};
            if (!open_store_only(dir.p, &c, &code)) FAIL("preappend.mkdir retry failed: %s", code);
            /* The retry recreates and syncs the directory whose parent sync failed. */
            if (c.mkdir != 3 - skip || c.subdir != 2)
                FAIL("preappend.mkdir(mode %d, skip %u) retry synced %u/%u", mode, skip, c.mkdir, c.subdir);
            open_ok(&se, dir.p, &(launch_t){.cell = "cell_counter_v1"});
            CHECK(al_host_generation(se.h) == 1 && records_where(dir.p, "commit", NULL, 0) == 1);
            close_session(&se);
        }
    }
    /* (b.2) store.subdir.dirsync: artifacts/ then checkpoints/ in an existing store. */
    for (int mode = AL_STORE_FAIL; mode <= AL_STORE_FAIL_AFTER; mode++) {
        for (unsigned skip = 0; skip < 2; skip++) {
            path_t dir = new_dir("preappend-subdir");
            disarm();
            arm("store.subdir.dirsync", mode, skip);
            dirsyncs_t c = {0};
            const char *code;
            if (open_store_only(dir.p, &c, &code) || strcmp(code, "E_STORE_WRITE") != 0)
                FAIL("preappend.subdir(mode %d, skip %u): open did not fail with E_STORE_WRITE (%s)", mode, skip,
                     code);
            CHECK(!armed_left() && c.mkdir == 0 && c.subdir == skip + 1);
            CHECK(exists(P("%s/artifacts", dir.p)) == (skip == 1) && !exists(P("%s/checkpoints", dir.p)));
            CHECK(!exists(journal_of(dir.p)));
            disarm();
            c = (dirsyncs_t){0};
            if (!open_store_only(dir.p, &c, &code)) FAIL("preappend.subdir retry failed: %s", code);
            if (c.subdir != 2 - skip || c.mkdir != 0)
                FAIL("preappend.subdir(mode %d, skip %u) retry synced %u/%u", mode, skip, c.mkdir, c.subdir);
            open_ok(&se, dir.p, &(launch_t){.cell = "cell_counter_v1"});
            CHECK(al_host_generation(se.h) == 1);
            close_session(&se);
        }
    }

    /* (c) Live state and grants after known pre-append failures of a widening patch. */
    static const char *const log_grant[] = {"log"};
    static const char *const two[] = {"log", "clock"};
    static const struct {
        const char *point;
        int mode;
        unsigned skip;
    } known[] = {
        {"artifact.write", AL_STORE_FAIL, 0},       {"artifacts.dirsync", AL_STORE_FAIL_AFTER, 0},
        {"checkpoint.sync", AL_STORE_FAIL, 0},      {"checkpoint.rename", AL_STORE_FAIL_AFTER, 0},
        {"checkpoint.dirsync", AL_STORE_FAIL, 0},   {"journal.append", AL_STORE_FAIL, 1},
        {"journal.torn", AL_STORE_FAIL, 1},
    };
    path_t s4 = new_dir("preappend-live");
    open_ok(&se, s4.p, &(launch_t){.cell = "cell_counter_v1", .grants = log_grant, .grant_count = 1, .grants_set = true});
    ticks(se.h, 3);
    char *before = state_text(se.h);
    CHECK(granted_count(se.h, "log") == 1);
    for (size_t i = 0; i < sizeof(known) / sizeof(known[0]); i++) {
        disarm();
        arm(known[i].point, known[i].mode, known[i].skip);
        r = call(se.h, "patch",
                 "{\"so_path\":\"%s\",\"ir_hash\":\"%s\",\"base_ir_hash\":\"%s\",\"grant\":[\"clock\"],"
                 "\"probation_ticks\":1}",
                 fx("cell_counter_clock"), IR_CK, IR_C1);
        if (ok(&r) || !is_str(&r, "error.code", "E_STORE_WRITE"))
            FAIL("preappend.live(%s): not vetoed: %s", known[i].point, r.text);
        drop(&r);
        CHECK(!armed_left());
        char *now = state_text(se.h);
        if (strcmp(now, before) != 0) FAIL("preappend.live(%s): live state changed:\n%s\n%s", known[i].point, before, now);
        free(now);
        CHECK(al_host_generation(se.h) == 1 && al_host_status(se.h) == AL_HOST_RUNNING);
        if (granted_count(se.h, NULL) != 1) FAIL("preappend.live(%s): grants changed", known[i].point);
        granted_count(se.h, "log");
    }
    disarm();
    crash_session(&se);
    /* The stored grants are the committed ones: widening at launch is a mismatch. */
    r = open_fail(s4.p, &(launch_t){.restore = true, .grants = two, .grant_count = 2, .grants_set = true},
                  "E_STORE_MISMATCH");
    drop(&r);
    open_ok(&se, s4.p, &(launch_t){.restore = true});
    CHECK(granted_count(se.h, "log") == 1 && al_host_generation(se.h) == 1);
    close_session(&se);
    free(before);
}

/* store.torn-corrupt: (a) a last line cut at every offset; (b) duplicate seq;
 * (c) checkpoint files that no record names. */
static void test_store_torn_corrupt(void)
{
    path_t store = new_dir("torn");
    session_t se;
    open_ok(&se, store.p, &(launch_t){.cell = "cell_counter_v1"});
    CHECK(patch_ok(se.h, "cell_counter_v2", IR_C2, IR_C1, 0) == 2);
    crash_session(&se); /* reserve 1, commit 2, reserve 3, commit 4 */
    const char *journal = journal_of(store.p);
    path_t jp = keep_path(journal);
    size_t len;
    char *orig = slurp(jp.p, &len);
    CHECK(journal_count(store.p) == 4 && len > 0 && orig[len - 1] == '\n');
    size_t prefix = len - 1;
    while (prefix > 0 && orig[prefix - 1] != '\n') prefix--;

    /* (a) Cut the commit line after k of its bytes, k = 0 .. its length without the newline. */
    for (size_t k = 0; prefix + k < len; k++) {
        spit(jp.p, orig, prefix + k);
        open_ok(&se, store.p, &(launch_t){.restore = true});
        reply_t r = report(&se);
        if (num(&r, "store.gen") != 1 || has_warning(&r, "torn_tail") != (k > 0))
            FAIL("torn.offset %zu: %s", k, r.text);
        drop(&r);
        /* Trimmed under the lock before the next append, which then lands cleanly. */
        if (size_of(jp.p) != (long long)prefix) FAIL("torn.offset %zu: tail not trimmed", k);
        ticks(se.h, 1);
        CHECK(checkpoint_ok(se.h, 1) == 4);
        crash_session(&se);
        CHECK(journal_count(store.p) == 4);
        size_t n;
        char *now = slurp(jp.p, &n);
        CHECK(n > prefix && memcmp(now, orig, prefix) == 0 && now[n - 1] == '\n');
        free(now);
        reply_t last = journal_rec(store.p, -1);
        EXPECT(last, is_str(&last, "type", "checkpoint") && num(&last, "seq") == 4 && num(&last, "commit") == 2);
        drop(&last);
    }

    /* (b) A duplicate seq is corruption, never a torn tail: the journal is left as it was. */
    size_t line2 = 0; /* offset of the second line */
    while (orig[line2] != '\n') line2++;
    line2++;
    size_t line3 = line2;
    while (orig[line3] != '\n') line3++;
    line3++;
    char *dup = malloc(2 * len);
    CHECK(dup);
    /* b.1: the last record repeated verbatim */
    memcpy(dup, orig, len);
    memcpy(dup + len, orig + prefix, len - prefix);
    size_t dlen = len + (len - prefix);
    spit(jp.p, dup, dlen);
    reply_t r = open_fail(store.p, &(launch_t){.restore = true}, "E_STORE_CORRUPT");
    EXPECT(r, num(&r, "error.details.line") == 5 && num(&r, "error.details.offset") == (int64_t)len);
    drop(&r);
    if (!same_bytes(jp.p, dup, dlen)) FAIL("torn.duplicate_last: the journal was modified");
    /* b.2: the second record repeated in the middle */
    memcpy(dup, orig, line3);
    memcpy(dup + line3, orig + line2, line3 - line2);
    memcpy(dup + line3 + (line3 - line2), orig + line3, len - line3);
    dlen = len + (line3 - line2);
    spit(jp.p, dup, dlen);
    r = open_fail(store.p, &(launch_t){.restore = true}, "E_STORE_CORRUPT");
    EXPECT(r, num(&r, "error.details.line") == 3 && num(&r, "error.details.offset") == (int64_t)line3);
    drop(&r);
    if (!same_bytes(jp.p, dup, dlen)) FAIL("torn.duplicate_middle: the journal was modified");
    /* b.3: the same duplicate without its newline is only a torn tail */
    memcpy(dup, orig, len);
    memcpy(dup + len, orig + prefix, len - prefix - 1);
    spit(jp.p, dup, len + (len - prefix - 1));
    open_ok(&se, store.p, &(launch_t){.restore = true});
    r = report(&se);
    EXPECT(r, is_str(&r, "store.warnings[0].kind", "torn_tail") && num(&r, "store.gen") == 2);
    drop(&r);
    CHECK(size_of(jp.p) == (long long)len);
    crash_session(&se);
    free(dup);

    /* (c) Files no record names: the orphan 4.alstate left by (a) shares the seq of the
     * commit without a checkpoint; plus a copy of a valid file and garbage. */
    spit(jp.p, orig, len);
    CHECK(exists(ckpt(store.p, 4)));
    copy_path(ckpt(store.p, 2), ckpt(store.p, 900));
    spit(ckpt(store.p, 901), "garbage", 7);
    open_ok(&se, store.p, &(launch_t){.restore = true});
    r = report(&se);
    EXPECT(r, num(&r, "store.checkpoint.seq") == 2 && count(&r, "store.replayed") == 1 &&
                  num(&r, "store.replayed[0]") == 4);
    EXPECT(r, count(&r, "store.warnings") == 0 && num(&r, "store.gen") == 2 && num(&r, "store.tick") == 0);
    drop(&r);
    CHECK(state_i64(se.h, "count") == 0);
    close_session(&se);
    free(orig);
}

/* store.uncertain: an uncertain append of a record that is not a commit. */
typedef enum { EV_EXEC, EV_FAULT, EV_CHECKPOINT } event_kind_t;

static void uncertain_event(event_kind_t kind, const char *point, int mode, bool survives)
{
    static const char *const names[] = {"exec", "fault", "checkpoint"};
    path_t store = new_dir("uncertain-event");
    session_t se;
    bool unit = kind == EV_EXEC;
    const char *cell = kind == EV_EXEC ? "unit_cell_next" : kind == EV_FAULT ? "unit_cell" : "cell_counter_v1";
    open_ok(&se, store.p, &(launch_t){.cell = cell, .unit = unit});
    disarm();
    reply_t r;
    if (kind == EV_EXEC) {
        ticks(se.h, 4);
        arm(point, mode, 0);
        r = exec_unit(se.h, "unit_exec");
        /* The exec ran; its record is what is uncertain. The reply is not asserted:
         * the host replies before the observer journals the record. */
        drop(&r);
    } else if (kind == EV_FAULT) {
        ticks(se.h, 13);
        arm(point, mode, 0);
        ticks(se.h, 1);
        CHECK(al_host_status(se.h) == AL_HOST_PARKED);
    } else {
        ticks(se.h, 3);
        arm(point, mode, 0);
        r = call(se.h, "checkpoint", NULL);
        if (ok(&r) || !is_str(&r, "error.code", "E_STORE_WRITE") || !flag(&r, "error.details.indeterminate"))
            FAIL("uncertain.%s(%s, %d): %s", names[kind], point, mode, r.text);
        drop(&r);
        CHECK(exists(ckpt(store.p, 3)));
    }
    if (armed_left()) FAIL("uncertain.%s(%s, %d): point not reached", names[kind], point, mode);
    /* The writer stops: no further store mutation is accepted. */
    r = call(se.h, "checkpoint", NULL);
    if (ok(&r) || !flag(&r, "error.details.writer_stopped"))
        FAIL("uncertain.%s(%s, %d): writer still accepts: %s", names[kind], point, mode, r.text);
    drop(&r);
    if (kind == EV_CHECKPOINT) {
        r = patch(se.h, "cell_counter_v2", IR_C2, IR_C1, 0);
        EXPECT(r, !ok(&r) && flag(&r, "error.details.writer_stopped"));
        drop(&r);
        CHECK(al_host_generation(se.h) == 1);
    }
    close_session(&se); /* the stopped writer writes no shutdown checkpoint */
    CHECK(journal_count(store.p) == 3);
    reply_t last = journal_rec(store.p, -1);
    EXPECT(last, is_str(&last, "type", names[kind]) && num(&last, "seq") == 3);
    drop(&last);
    if (!survives) drop_last_line(store.p);

    /* Reopen: the record exists iff its complete line survived. */
    open_ok(&se, store.p, &(launch_t){.restore = true, .unit = unit});
    r = report(&se);
    if (kind == EV_EXEC) {
        EXPECT(r, count(&r, "store.skipped_exec") == (survives ? 1u : 0u) && num(&r, "store.checkpoint.seq") == 2);
    } else if (kind == EV_CHECKPOINT) {
        EXPECT(r, num(&r, "store.checkpoint.seq") == (survives ? 3 : 2) && num(&r, "store.tick") == (survives ? 3 : 0));
        EXPECT(r, count(&r, "store.warnings") == 0);
    }
    drop(&r);
    if (kind == EV_CHECKPOINT) CHECK(state_i64(se.h, "count") == (survives ? 3 : 0));
    if (kind == EV_EXEC) {
        r = call(se.h, "history", NULL);
        EXPECT(r, count(&r, "result.entries") == (survives ? 2u : 1u));
        drop(&r);
    }
    CHECK(records_where(store.p, names[kind], NULL, 0) == (survives ? 1u : 0u));
    /* The writer works again and numbers above every surviving record. */
    uint64_t tick = al_host_tick_count(se.h);
    CHECK(checkpoint_ok(se.h, tick) == (survives ? 4u : 3u));
    close_session(&se);
}

static void test_store_uncertain(void)
{
    for (event_kind_t kind = EV_EXEC; kind <= EV_CHECKPOINT; kind++) {
        uncertain_event(kind, "journal.append", AL_STORE_FAIL_AFTER, true);
        uncertain_event(kind, "journal.append", AL_STORE_FAIL_AFTER, false);
        uncertain_event(kind, "journal.sync", AL_STORE_FAIL, true);
        uncertain_event(kind, "journal.sync", AL_STORE_FAIL_AFTER, false);
    }
}

/* store.after-sync: HEAD failures after the journal sync, and a missing or stale HEAD. */
static void test_store_after_sync(void)
{
    static const char *const points[] = {"head.write", "head.sync", "head.dirsync"};
    for (size_t i = 0; i < sizeof(points) / sizeof(points[0]); i++) {
        for (int mode = AL_STORE_FAIL; mode <= AL_STORE_FAIL_AFTER; mode++) {
            path_t store = new_dir("after-sync");
            session_t se;
            open_ok(&se, store.p, &(launch_t){.cell = "cell_counter_v1"});
            disarm();
            arm(points[i], mode, 0);
            reply_t r = patch(se.h, "cell_counter_v2", IR_C2, IR_C1, 0);
            if (!ok(&r)) FAIL("after_sync(%s, %d): the commit did not stand: %s", points[i], mode, r.text);
            drop(&r);
            CHECK(!armed_left() && al_host_generation(se.h) == 2);
            CHECK(records_where(store.p, "commit", "gen", 2) == 1 && !exists(P("%s/HEAD.tmp", store.p)));
            bool renamed = strcmp(points[i], "head.dirsync") == 0;
            expect_head(store.p, renamed ? 4 : 2);
            crash_session(&se);
            open_ok(&se, store.p, &(launch_t){.restore = true});
            r = report(&se);
            EXPECT(r, num(&r, "store.gen") == 2 && num(&r, "store.commit_id") == 4);
            EXPECT(r, count(&r, "store.warnings") == (renamed ? 0u : 1u));
            if (!renamed) EXPECT(r, is_str(&r, "store.warnings[0].kind", "head_rebuilt"));
            drop(&r);
            expect_head(store.p, 4);
            CHECK(al_host_generation(se.h) == 2 && records_where(store.p, "commit", "gen", 2) == 1);
            CHECK(patch_ok(se.h, "cell_counter_v3", IR_C3, IR_C2, 0) == 3); /* the writer was never stopped */
            close_session(&se);
        }
    }

    /* Missing, stale (an older commit) and unknown HEAD are rebuilt from the journal. */
    path_t store = new_dir("after-sync-head");
    session_t se;
    open_ok(&se, store.p, &(launch_t){.cell = "cell_counter_v1"});
    CHECK(patch_ok(se.h, "cell_counter_v2", IR_C2, IR_C1, 0) == 2);
    CHECK(patch_ok(se.h, "cell_counter_v3", IR_C3, IR_C2, 0) == 3);
    crash_session(&se);
    expect_head(store.p, 6);
    static const char *const heads[] = {NULL, "2\n", "4\n", "5\n", "99\n"};
    for (size_t i = 0; i < sizeof(heads) / sizeof(heads[0]); i++) {
        if (heads[i]) spit(P("%s/HEAD", store.p), heads[i], strlen(heads[i]));
        else CHECK(unlink(P("%s/HEAD", store.p)) == 0);
        open_ok(&se, store.p, &(launch_t){.restore = true});
        reply_t r = report(&se);
        if (count(&r, "store.warnings") != 1 || !is_str(&r, "store.warnings[0].kind", "head_rebuilt"))
            FAIL("after_sync.head(%s): %s", heads[i] ? heads[i] : "missing", r.text);
        EXPECT(r, num(&r, "store.commit_id") == 6 && num(&r, "store.gen") == 3);
        drop(&r);
        CHECK(al_host_generation(se.h) == 3);
        crash_session(&se);
        expect_head(store.p, 6);
    }
}

static void *cell_main(void *arg)
{
    (void)arg;
    static const struct {
        const char *name;
        void (*fn)(void);
    } tests[] = {
        {"create_and_reopen", test_create_and_reopen}, {"result_anchors", test_result_anchors},
        {"replay", test_replay}, {"rollbacks", test_rollbacks}, {"snapshot_rollback", test_snapshot_rollback},
        {"exec", test_exec}, {"publication_faults", test_publication_faults},
        {"root_commit_fault", test_root_commit_fault},
        {"corrupt_journal", test_corrupt_journal}, {"open_errors", test_open_errors},
        {"lineage_broken", test_lineage_broken}, {"checkpoint_fallback", test_checkpoint_fallback},
        {"retention", test_retention}, {"restore_twice", test_restore_twice},
        {"fault_restore", test_fault_restore},
        {"store_identity", test_store_identity}, {"store_preappend", test_store_preappend},
        {"store_torn_corrupt", test_store_torn_corrupt}, {"store_uncertain", test_store_uncertain},
        {"store_after_sync", test_store_after_sync},
        {"extension", test_extension}, /* last: process-wide extension state */
    };
    const char *only = getenv("AL_TEST_STORE_ONLY");
    for (size_t i = 0; i < sizeof(tests) / sizeof(tests[0]); i++) {
        if (only && strcmp(only, tests[i].name) != 0) continue;
        disarm();
        tests[i].fn();
        fprintf(stderr, "  store: %s ok\n", tests[i].name);
    }
    return NULL;
}

int main(void)
{
    const struct rlimit no_core = {0, 0};
    CHECK(setrlimit(RLIMIT_CORE, &no_core) == 0);
    alarm(300);
    build_dir = getenv("AGENTLANG_BUILD_DIR");
    if (!build_dir) build_dir = "build";
    const char *tmp = getenv("TMPDIR");
    snprintf(tmp_root, sizeof(tmp_root), "%s/al-test-store-XXXXXX", tmp && *tmp ? tmp : "/tmp");
    CHECK(mkdtemp(tmp_root));
    al_platform_set_log_sink(quiet_log, NULL);
    CHECK(al_host_run_cell_thread(0, cell_main, NULL, NULL) == 0);
    al_platform_set_log_sink(NULL, NULL);
    remove_tree(tmp_root);
    return 0;
}
