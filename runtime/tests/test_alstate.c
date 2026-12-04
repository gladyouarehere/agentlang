#define _XOPEN_SOURCE 700
/* Digests and the ALSTATE1 checkpoint codec (DESIGN.md §7.8). */
#include "agentlang_store.h"
#include "agentlang_reflect.h"

#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int failures;
#define CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #cond); \
        ++failures; \
    } \
} while (0)

#define RETIRED (AL_ARENA_NIL - 1u)

/* ---- Byte buffers, sinks and readers ------------------------------------------- */

typedef struct {
    unsigned char *data;
    size_t len, cap;
} buf_t;

static bool buf_sink(void *user, const void *bytes, size_t len)
{
    buf_t *b = user;
    if (b->len + len > b->cap) {
        size_t cap = b->cap ? b->cap : 256;
        while (cap < b->len + len) cap *= 2;
        unsigned char *grown = realloc(b->data, cap);
        if (!grown) return false;
        b->data = grown;
        b->cap = cap;
    }
    memcpy(b->data + b->len, bytes, len);
    b->len += len;
    return true;
}

static bool failing_sink(void *user, const void *bytes, size_t len)
{
    (void)user; (void)bytes; (void)len;
    return false;
}

typedef struct {
    const unsigned char *data;
    size_t len;
} mem_t;

static bool mem_read_at(void *user, uint64_t offset, void *out, size_t len)
{
    const mem_t *m = user;
    if (offset > m->len || len > m->len - offset) return false;
    memcpy(out, m->data + offset, len);
    return true;
}

static void put_le(unsigned char *out, uint64_t v, unsigned n)
{
    for (unsigned i = 0; i < n; i++) out[i] = (unsigned char)(v >> (8 * i));
}

static void fix_crc(unsigned char *file, size_t len)
{
    put_le(file + len - 4, al_crc32_update(0, file, len - 4), 4);
}

/* ---- 1. SHA-256 ----------------------------------------------------------------- */

static void sha_hex(const void *data, size_t len, char hex[65])
{
    al_sha256_t s;
    unsigned char d[32];
    al_sha256_init(&s);
    al_sha256_update(&s, data, len);
    al_sha256_final(&s, d);
    al_sha256_hex(d, hex);
}

static void test_sha256(void)
{
    char hex[65];
    sha_hex("", 0, hex);
    CHECK(!strcmp(hex, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
    sha_hex("abc", 3, hex);
    CHECK(!strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    const char *m448 = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    sha_hex(m448, strlen(m448), hex);
    CHECK(!strcmp(hex, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"));
    CHECK(strlen(hex) == 64);
    for (size_t i = 0; i < 64; i++)
        CHECK((hex[i] >= '0' && hex[i] <= '9') || (hex[i] >= 'a' && hex[i] <= 'f'));

    enum { MILLION = 1000000 };
    unsigned char *a = malloc(MILLION);
    CHECK(a != NULL);
    if (!a) return;
    memset(a, 'a', MILLION);
    char one[65];
    sha_hex(a, MILLION, one);
    CHECK(!strcmp(one, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"));
    static const size_t chunks[] = {1, 3, 7, 55, 56, 63, 64, 65, 127, 1000, 4093};
    for (size_t c = 0; c < sizeof(chunks) / sizeof(chunks[0]); c++) {
        al_sha256_t s;
        unsigned char d[32];
        al_sha256_init(&s);
        for (size_t at = 0; at < MILLION;) {
            size_t take = MILLION - at < chunks[c] ? MILLION - at : chunks[c];
            al_sha256_update(&s, a + at, take);
            at += take;
        }
        al_sha256_final(&s, d);
        al_sha256_hex(d, hex);
        CHECK(!strcmp(hex, one));
    }
    /* Every short length, one-shot against byte-at-a-time. */
    for (size_t len = 0; len < 200; len++) {
        char ref[65];
        sha_hex(a, len, ref);
        al_sha256_t s;
        unsigned char d[32];
        al_sha256_init(&s);
        for (size_t i = 0; i < len; i++) al_sha256_update(&s, a + i, 1);
        al_sha256_final(&s, d);
        al_sha256_hex(d, hex);
        CHECK(!strcmp(hex, ref));
    }
    free(a);
}

/* ---- 2. CRC-32 ------------------------------------------------------------------ */

static void test_crc32(void)
{
    const char *s = "123456789";
    CHECK(al_crc32_update(0, s, 9) == 0xcbf43926u);
    CHECK(al_crc32_update(0, s, 0) == 0);
    for (size_t split = 0; split <= 9; split++)
        CHECK(al_crc32_update(al_crc32_update(0, s, split), s + split, 9 - split) == 0xcbf43926u);
}

/* ---- 3. Golden fixture ---------------------------------------------------------- */

typedef struct { uint8_t tag; uint32_t value; } opt_u32;
typedef struct {
    float z;
    uint16_t matrix[2][2];
    opt_u32 maybe;
    al_arena_t empty;
    al_arena_t slots;
} golden_t;

enum { G_F32, G_U16, G_ROW, G_MATRIX, G_U32, G_OPT, G_U8, G_EMPTY, G_SLOTS, G_ROOT, G_N };
#define FIELD(T, member, index) {#member, index, (uint32_t)offsetof(T, member)}
static const al_field_desc_t golden_fields[] = {
    FIELD(golden_t, z, G_F32), FIELD(golden_t, matrix, G_MATRIX), FIELD(golden_t, maybe, G_OPT),
    FIELD(golden_t, empty, G_EMPTY), FIELD(golden_t, slots, G_SLOTS),
};
static const al_type_desc_t golden_types[G_N] = {
    [G_F32] = {.kind = AL_K_F32, .size = 4, .align = 4, .is_copy = 1},
    [G_U16] = {.kind = AL_K_U16, .size = 2, .align = 2, .is_copy = 1},
    [G_ROW] = {.kind = AL_K_ARRAY, .size = 4, .align = 2, .is_copy = 1, .elem = G_U16, .count = 2},
    [G_MATRIX] = {.kind = AL_K_ARRAY, .size = 8, .align = 2, .is_copy = 1, .elem = G_ROW, .count = 2},
    [G_U32] = {.kind = AL_K_U32, .size = 4, .align = 4, .is_copy = 1},
    [G_OPT] = {.kind = AL_K_OPTION, .size = sizeof(opt_u32), .align = _Alignof(opt_u32),
               .is_copy = 1, .elem = G_U32, .payload_offset = offsetof(opt_u32, value)},
    [G_U8] = {.kind = AL_K_U8, .size = 1, .align = 1, .is_copy = 1},
    [G_EMPTY] = {.kind = AL_K_ARENA, .size = sizeof(al_arena_t), .align = 8, .elem = G_U8},
    [G_SLOTS] = {.kind = AL_K_ARENA, .size = sizeof(al_arena_t), .align = 8, .elem = G_U16},
    [G_ROOT] = {.kind = AL_K_STRUCT, .size = sizeof(golden_t), .align = _Alignof(golden_t),
                .count = 5, .fields = golden_fields},
};

static char hash1[65], hash2[65], hash3[65];
static const char *const target = "x86_64-unknown-linux-gnu";

static al_alstate_anchor_t golden_anchor(void)
{
    return (al_alstate_anchor_t){target, 1, 1, 7, hash1, hash2};
}

enum { GOLDEN_LEN = 253, PAYLOAD_LEN = 55, PAYLOAD_OFF = 8 + 2 + 24 + 24 + 128 + 8 };

static const unsigned char golden_payload[PAYLOAD_LEN] = {
    0x00, 0x00, 0x00, 0x80, 0x01, 0x00, 0x02, 0x00, 0x03, 0x00, 0x04, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0xff,
    0x04, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00,
    0x02, 0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0xff,
    0x03, 0x00, 0x00, 0x00, 0x34, 0x12,
    0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xfe, 0xff, 0xff, 0xff,
};

/* Payload offsets used by the negative fixtures. */
enum { P_TAG = 12, P_SLOTS_HIGH = 21, P_SLOT2_LINK = 47 };

static void golden_expected(unsigned char out[GOLDEN_LEN])
{
    size_t at = 0;
    memcpy(out + at, "ALSTATE1", 8); at += 8;
    put_le(out + at, 24, 2); at += 2;
    memcpy(out + at, target, 24); at += 24;
    put_le(out + at, 1, 8); at += 8;
    put_le(out + at, 1, 8); at += 8;
    put_le(out + at, 7, 8); at += 8;
    memset(out + at, '1', 64); at += 64;
    memset(out + at, '2', 64); at += 64;
    put_le(out + at, PAYLOAD_LEN, 8); at += 8;
    CHECK(at == PAYLOAD_OFF);
    memcpy(out + at, golden_payload, PAYLOAD_LEN); at += PAYLOAD_LEN;
    static const unsigned char trailer[4] = {0x1a, 0xb8, 0xe2, 0xfd};
    memcpy(out + at, trailer, 4); at += 4;
    CHECK(at == GOLDEN_LEN);
}

static void build_golden(al_domain_t *d, golden_t *g)
{
    memset(g, 0, sizeof(*g));
    g->z = -0.0f;
    g->matrix[0][0] = 1; g->matrix[0][1] = 2; g->matrix[1][0] = 3; g->matrix[1][1] = 4;
    g->maybe.tag = 0;
    al_arena_init_in(&g->empty, 1, 1);
    al_arena_init_in(&g->slots, 2, 2);
    al_arena_t *a = &g->slots;
    a->cap = 8;
    a->slots = al_domain_alloc(d, (size_t)a->cap * a->stride, a->align);
    a->gens = al_domain_alloc(d, (size_t)a->cap * sizeof(uint32_t), _Alignof(uint32_t));
    CHECK(a->slots && a->gens);
    a->high = 4;
    a->len = 1;
    a->free_head = 2;
    const uint32_t gens[8] = {2, 3, 4, RETIRED, 0, 0, 0, 0};
    memcpy(a->gens, gens, sizeof(gens));
    uint32_t nil = AL_ARENA_NIL, zero = 0;
    uint16_t value = 0x1234;
    memcpy(al_arena_slot(a, 0), &nil, 4);
    memcpy(al_arena_slot(a, 1), &value, 2);
    memcpy(al_arena_slot(a, 2), &zero, 4);
}

/* The same value with every unused native byte set to 0xA5 and both buffers
 * of slots at new addresses. */
static void build_poisoned(al_domain_t *d, const golden_t *src, golden_t *g)
{
    memset(g, 0xA5, sizeof(*g));
    g->z = src->z;
    memcpy(g->matrix, src->matrix, sizeof(g->matrix));
    g->maybe.tag = 0; /* value and padding stay poisoned */
    g->empty = src->empty;
    g->slots = src->slots;
    al_arena_t *a = &g->slots;
    a->slots = al_domain_alloc(d, (size_t)a->cap * a->stride, a->align);
    a->gens = al_domain_alloc(d, (size_t)a->cap * sizeof(uint32_t), _Alignof(uint32_t));
    CHECK(a->slots && a->gens);
    CHECK(a->slots != src->slots.slots && a->gens != src->slots.gens);
    memset(a->slots, 0xA5, (size_t)a->cap * a->stride);
    memcpy(a->gens, src->slots.gens, (size_t)a->cap * sizeof(uint32_t));
    memcpy(al_arena_slot(a, 0), al_arena_slot(&src->slots, 0), 4);
    memcpy(al_arena_slot(a, 1), al_arena_slot(&src->slots, 1), 2);
    memcpy(al_arena_slot(a, 2), al_arena_slot(&src->slots, 2), 4);
}

static bool encode(const al_type_desc_t *types, uint32_t type, const void *state,
                   const al_alstate_anchor_t *anchor, buf_t *out, al_alstate_error_t *err)
{
    out->len = 0;
    uint64_t bytes = 0;
    bool ok = al_alstate_encode(types, type, state, anchor, buf_sink, out, &bytes, err);
    if (ok) CHECK(bytes == out->len);
    return ok;
}

typedef struct {
    uint32_t calls, deny;
    size_t sizes[16];
} hook_t;

static bool hook(void *user, uint32_t index, size_t bytes)
{
    hook_t *h = user;
    CHECK(index == h->calls);
    if (h->calls < 16) h->sizes[h->calls] = bytes;
    h->calls++;
    return index != h->deny;
}

static bool decode_mem(const unsigned char *data, size_t len, const al_alstate_anchor_t *expect,
                       const al_type_desc_t *types, uint32_t type,
                       const al_alstate_decode_opts_t *opts, void **state, al_domain_t **domain,
                       al_alstate_error_t *err)
{
    mem_t m = {data, len};
    al_alstate_reader_t r = {mem_read_at, &m, len};
    *state = (void *)1;
    *domain = (al_domain_t *)1;
    bool ok = al_alstate_decode(&r, expect, types, type, opts, state, domain, err);
    if (!ok) CHECK(*state == NULL && *domain == NULL);
    return ok;
}

static golden_t live;
static buf_t live_check;

static void check_live_unchanged(const unsigned char *expected)
{
    al_alstate_error_t err;
    al_alstate_anchor_t anchor = golden_anchor();
    CHECK(encode(golden_types, G_ROOT, &live, &anchor, &live_check, &err));
    CHECK(live_check.len == GOLDEN_LEN && !memcmp(live_check.data, expected, GOLDEN_LEN));
}

/* Decoding must fail with code; with alloc_free, before any allocation. */
static void expect_fail_at(int line, const unsigned char *data, size_t len,
                           const al_alstate_anchor_t *expect, const char *code, bool alloc_free)
{
    hook_t h = {.deny = UINT32_MAX};
    al_alstate_decode_opts_t opts = {.may_alloc = hook, .user = &h};
    void *state;
    al_domain_t *domain;
    al_alstate_error_t err = {0};
    bool ok = decode_mem(data, len, expect, golden_types, G_ROOT, &opts, &state, &domain, &err);
    if (ok || !err.code || strcmp(err.code, code) || (alloc_free && h.calls)) {
        fprintf(stderr, "%s:%d: expected %s (alloc_free %d), got %s (%s), %u allocations\n",
                __FILE__, line, code, alloc_free, ok ? "success" : err.code,
                err.reason ? err.reason : "", h.calls);
        ++failures;
    }
    if (ok) al_domain_destroy(domain);
}
#define EXPECT_FAIL(data, len, expect, code, alloc_free) \
    expect_fail_at(__LINE__, data, len, expect, code, alloc_free)

static void check_restored_allocations(golden_t *g, al_domain_t *d)
{
    const char *why = NULL;
    CHECK(al_reflect_validate(golden_types, G_ROOT, g, &why));
    CHECK(g->slots.cap == 8 && g->slots.high == 4 && g->slots.len == 1 && g->slots.free_head == 2);
    CHECK(g->empty.cap == 0 && g->empty.slots == NULL && g->empty.gens == NULL &&
          g->empty.free_head == AL_ARENA_NIL);
    CHECK(g->maybe.tag == 0 && g->maybe.value == 0);
    CHECK(signbit(g->z) && g->z == 0.0f);
    CHECK(g->matrix[1][0] == 3);
    static const uint32_t want[3][2] = {{2, 5}, {0, 3}, {4, 1}};
    for (size_t i = 0; i < 3; i++) {
        uint16_t v = (uint16_t)(0x100 + i);
        al_handle_t h;
        CHECK(al_arena_alloc_in(d, &g->slots, &v, sizeof(v), &h));
        CHECK(h.index == want[i][0] && h.gen == want[i][1]);
    }
    CHECK(al_reflect_validate(golden_types, G_ROOT, g, &why));
}

static void test_golden(void)
{
    unsigned char expected[GOLDEN_LEN];
    golden_expected(expected);
    al_domain_t *d = al_domain_create(0);
    CHECK(d != NULL);
    if (!d) return;
    golden_t g, poisoned;
    build_golden(d, &g);
    const char *why = NULL;
    CHECK(al_reflect_validate(golden_types, G_ROOT, &g, &why));
    al_alstate_anchor_t anchor = golden_anchor();
    al_alstate_error_t err;
    uint64_t m = 0;
    CHECK(al_alstate_payload_size(golden_types, G_ROOT, &g, &m, &err) && m == PAYLOAD_LEN);
    buf_t file = {0}, again = {0};
    CHECK(encode(golden_types, G_ROOT, &g, &anchor, &file, &err));
    CHECK(file.len == GOLDEN_LEN && !memcmp(file.data, expected, GOLDEN_LEN));

    build_poisoned(d, &g, &poisoned);
    CHECK(al_reflect_validate(golden_types, G_ROOT, &poisoned, &why));
    CHECK(encode(golden_types, G_ROOT, &poisoned, &anchor, &again, &err));
    CHECK(again.len == GOLDEN_LEN && !memcmp(again.data, expected, GOLDEN_LEN));

    /* Encoder errors. */
    al_alstate_anchor_t bad = anchor;
    bad.ir_hash = "1111";
    CHECK(!encode(golden_types, G_ROOT, &g, &bad, &again, &err) &&
          !strcmp(err.code, "E_CHECKPOINT_INVALID"));
    bad = anchor;
    bad.target = NULL;
    CHECK(!encode(golden_types, G_ROOT, &g, &bad, &again, &err) &&
          !strcmp(err.code, "E_CHECKPOINT_INVALID"));
    CHECK(!al_alstate_encode(golden_types, G_ROOT, &g, &anchor, failing_sink, NULL, NULL, &err) &&
          !strcmp(err.code, "E_IO"));
    golden_t broken = g;
    broken.maybe.tag = 2;
    CHECK(!encode(golden_types, G_ROOT, &broken, &anchor, &again, &err) &&
          !strcmp(err.code, "E_STATE_INVALID"));
    CHECK(!al_alstate_payload_size(golden_types, G_ROOT, &broken, &m, &err) &&
          !strcmp(err.code, "E_STATE_INVALID"));

    /* In-memory decode. */
    void *state;
    al_domain_t *dd;
    CHECK(decode_mem(file.data, file.len, &anchor, golden_types, G_ROOT, NULL, &state, &dd, &err));
    if (state && dd) {
        CHECK(al_domain_count(dd) == 3);
        check_restored_allocations(state, dd);
        al_domain_destroy(dd);
    }

    /* File decode through the fd reader. */
    const char *tmp = getenv("TMPDIR");
    char dir[4096], path[4200];
    snprintf(dir, sizeof(dir), "%s/alstate-XXXXXX", tmp && *tmp ? tmp : "/tmp");
    CHECK(mkdtemp(dir) != NULL);
    snprintf(path, sizeof(path), "%s/1.alstate", dir);
    int fd = open(path, O_RDWR | O_CREAT | O_EXCL, 0600);
    CHECK(fd >= 0);
    if (fd >= 0) {
        CHECK(write(fd, file.data, file.len) == (ssize_t)file.len);
        al_alstate_reader_t r;
        CHECK(al_alstate_fd_reader(fd, &r) && r.size == GOLDEN_LEN);
        state = NULL;
        dd = NULL;
        CHECK(al_alstate_decode(&r, &anchor, golden_types, G_ROOT, NULL, &state, &dd, &err));
        if (state && dd) {
            check_restored_allocations(state, dd);
            al_domain_destroy(dd);
        }
        close(fd);
    }
    int dfd = open(dir, O_RDONLY);
    al_alstate_reader_t r;
    CHECK(dfd >= 0 && !al_alstate_fd_reader(dfd, &r));
    if (dfd >= 0) close(dfd);
    CHECK(!al_alstate_fd_reader(-1, &r));
    unlink(path);
    rmdir(dir);

    free(file.data);
    free(again.data);
    al_domain_destroy(d);
}

/* ---- 4. Negative fixtures ------------------------------------------------------- */

static void test_negative(void)
{
    unsigned char good[GOLDEN_LEN], f[GOLDEN_LEN + 1];
    golden_expected(good);
    al_alstate_anchor_t anchor = golden_anchor();
    al_domain_t *d = al_domain_create(0);
    CHECK(d != NULL);
    if (!d) return;
    build_golden(d, &live);
    check_live_unchanged(good);

    /* Cut off the last payload byte: m unchanged, then m and CRC adjusted. */
    memcpy(f, good, GOLDEN_LEN);
    memmove(f + PAYLOAD_OFF + PAYLOAD_LEN - 1, f + PAYLOAD_OFF + PAYLOAD_LEN, 4);
    EXPECT_FAIL(f, GOLDEN_LEN - 1, &anchor, "E_CHECKPOINT_INVALID", true);
    put_le(f + PAYLOAD_OFF - 8, PAYLOAD_LEN - 1, 8);
    fix_crc(f, GOLDEN_LEN - 1);
    EXPECT_FAIL(f, GOLDEN_LEN - 1, &anchor, "E_CHECKPOINT_INVALID", false);

    /* m = UINT64_MAX, with and without a recomputed CRC. */
    memcpy(f, good, GOLDEN_LEN);
    put_le(f + PAYLOAD_OFF - 8, UINT64_MAX, 8);
    EXPECT_FAIL(f, GOLDEN_LEN, &anchor, "E_CHECKPOINT_INVALID", true);
    fix_crc(f, GOLDEN_LEN);
    EXPECT_FAIL(f, GOLDEN_LEN, &anchor, "E_CHECKPOINT_INVALID", true);

    /* One appended byte. */
    memcpy(f, good, GOLDEN_LEN);
    f[GOLDEN_LEN] = 0;
    EXPECT_FAIL(f, GOLDEN_LEN + 1, &anchor, "E_CHECKPOINT_INVALID", true);

    /* With a recomputed CRC: option tag 2, high NIL, broken free lists. */
    memcpy(f, good, GOLDEN_LEN);
    f[PAYLOAD_OFF + P_TAG] = 2;
    fix_crc(f, GOLDEN_LEN);
    EXPECT_FAIL(f, GOLDEN_LEN, &anchor, "E_CHECKPOINT_INVALID", false);
    memcpy(f, good, GOLDEN_LEN);
    put_le(f + PAYLOAD_OFF + P_SLOTS_HIGH, AL_ARENA_NIL, 4);
    fix_crc(f, GOLDEN_LEN);
    EXPECT_FAIL(f, GOLDEN_LEN, &anchor, "E_CHECKPOINT_INVALID", false);
    static const uint32_t links[] = {2, 1, 3, 4, AL_ARENA_NIL};
    for (size_t i = 0; i < sizeof(links) / sizeof(links[0]); i++) {
        memcpy(f, good, GOLDEN_LEN);
        put_le(f + PAYLOAD_OFF + P_SLOT2_LINK, links[i], 4);
        fix_crc(f, GOLDEN_LEN);
        EXPECT_FAIL(f, GOLDEN_LEN, &anchor, "E_CHECKPOINT_INVALID", false);
    }

    /* Bad magic, other target (in the file or in the expectation). */
    memcpy(f, good, GOLDEN_LEN);
    f[7] = '2';
    fix_crc(f, GOLDEN_LEN);
    EXPECT_FAIL(f, GOLDEN_LEN, &anchor, "E_CHECKPOINT_INVALID", true);
    memcpy(f, good, GOLDEN_LEN);
    f[10] = 'y';
    fix_crc(f, GOLDEN_LEN);
    EXPECT_FAIL(f, GOLDEN_LEN, &anchor, "E_CHECKPOINT_TARGET", true);
    al_alstate_anchor_t other = anchor;
    other.target = "aarch64-unknown-linux-gnu";
    EXPECT_FAIL(good, GOLDEN_LEN, &other, "E_CHECKPOINT_TARGET", true);
    other.target = "x86_64-unknown-linux-gnux";
    EXPECT_FAIL(good, GOLDEN_LEN, &other, "E_CHECKPOINT_TARGET", true);

    /* Every anchor field. */
    other = anchor; other.commit_id = 2;
    EXPECT_FAIL(good, GOLDEN_LEN, &other, "E_CHECKPOINT_INVALID", true);
    other = anchor; other.gen = 2;
    EXPECT_FAIL(good, GOLDEN_LEN, &other, "E_CHECKPOINT_INVALID", true);
    other = anchor; other.tick = 8;
    EXPECT_FAIL(good, GOLDEN_LEN, &other, "E_CHECKPOINT_INVALID", true);
    other = anchor; other.ir_hash = hash3;
    EXPECT_FAIL(good, GOLDEN_LEN, &other, "E_CHECKPOINT_INVALID", true);
    other = anchor; other.state_type_hash = hash3;
    EXPECT_FAIL(good, GOLDEN_LEN, &other, "E_CHECKPOINT_INVALID", true);
    other = anchor; other.state_type_hash = "22";
    EXPECT_FAIL(good, GOLDEN_LEN, &other, "E_CHECKPOINT_INVALID", true);

    /* CRC mismatch. */
    memcpy(f, good, GOLDEN_LEN);
    f[PAYLOAD_OFF + 41] ^= 1;
    EXPECT_FAIL(f, GOLDEN_LEN, &anchor, "E_CHECKPOINT_INVALID", true);
    memcpy(f, good, GOLDEN_LEN);
    f[GOLDEN_LEN - 1] ^= 0x80;
    EXPECT_FAIL(f, GOLDEN_LEN, &anchor, "E_CHECKPOINT_INVALID", true);

    /* Every truncation. */
    for (size_t len = 0; len < GOLDEN_LEN; len++)
        EXPECT_FAIL(good, len, &anchor, "E_CHECKPOINT_INVALID", true);

    /* A reader that fails is an I/O error. */
    {
        mem_t m = {good, GOLDEN_LEN - 10};
        al_alstate_reader_t r = {mem_read_at, &m, GOLDEN_LEN};
        void *state;
        al_domain_t *dom;
        al_alstate_error_t err;
        CHECK(!al_alstate_decode(&r, &anchor, golden_types, G_ROOT, NULL, &state, &dom, &err) &&
              !strcmp(err.code, "E_IO") && !state && !dom);
    }

    check_live_unchanged(good);
    free(live_check.data);
    live_check = (buf_t){0};
    al_domain_destroy(d);
}

/* ---- 5. Quota and allocation failures ------------------------------------------- */

static void test_quota(void)
{
    unsigned char good[GOLDEN_LEN];
    golden_expected(good);
    al_alstate_anchor_t anchor = golden_anchor();
    al_domain_t *d = al_domain_create(0);
    CHECK(d != NULL);
    if (!d) return;
    build_golden(d, &live);

    const size_t root = sizeof(golden_t), slots = 8 * 4, gens = 8 * 4;
    void *state;
    al_domain_t *dom;
    al_alstate_error_t err;
    hook_t h = {.deny = UINT32_MAX};
    al_alstate_decode_opts_t opts = {.mem_limit = root - 1};
    CHECK(!decode_mem(good, GOLDEN_LEN, &anchor, golden_types, G_ROOT, &opts, &state, &dom, &err) &&
          !strcmp(err.code, "E_OOM"));
    opts.mem_limit = root + slots + gens - 1;
    CHECK(!decode_mem(good, GOLDEN_LEN, &anchor, golden_types, G_ROOT, &opts, &state, &dom, &err) &&
          !strcmp(err.code, "E_OOM"));
    opts = (al_alstate_decode_opts_t){.mem_limit = root + slots + gens, .may_alloc = hook,
                                      .user = &h};
    CHECK(decode_mem(good, GOLDEN_LEN, &anchor, golden_types, G_ROOT, &opts, &state, &dom, &err));
    CHECK(h.calls == 3 && h.sizes[0] == root && h.sizes[1] == slots && h.sizes[2] == gens);
    if (dom) {
        CHECK(al_domain_bytes(dom) == root + slots + gens);
        al_domain_destroy(dom);
    }
    for (uint32_t deny = 0; deny < 3; deny++) {
        h = (hook_t){.deny = deny};
        opts = (al_alstate_decode_opts_t){.may_alloc = hook, .user = &h};
        CHECK(!decode_mem(good, GOLDEN_LEN, &anchor, golden_types, G_ROOT, &opts, &state, &dom,
                          &err) && !strcmp(err.code, "E_OOM") && h.calls == deny + 1);
    }
    check_live_unchanged(good);
    free(live_check.data);
    live_check = (buf_t){0};
    al_domain_destroy(d);
}

/* ---- 6. Round trip of a richer state -------------------------------------------- */

typedef struct { int8_t a; int16_t b; int32_t c; int64_t d; } ints_t;
typedef struct { uint8_t a; uint16_t b; uint32_t c; uint64_t d; size_t e; } uints_t;
typedef struct { float f; double g; } floats_t;
typedef struct { bool flag; uint32_t color; al_handle_t h; } item_t;
typedef struct { uint8_t tag; item_t value; } opt_item_t;
typedef struct { uint8_t tag; double value; } opt_f64_t;
typedef struct { ints_t i; uints_t u; floats_t fl; } inner_t;
typedef struct {
    bool on;
    inner_t inner;
    item_t items[3];
    opt_item_t some, none;
    opt_f64_t real;
    al_arena_t numbers;
    uint32_t color;
    al_arena_t things;
} rich_t;

enum {
    R_BOOL, R_I8, R_I16, R_I32, R_I64, R_U8, R_U16, R_U32, R_U64, R_USIZE, R_F32, R_F64,
    R_COLOR, R_HANDLE, R_INTS, R_UINTS, R_FLOATS, R_INNER, R_ITEM, R_ITEMS, R_OPT_ITEM,
    R_OPT_F64, R_NUMBERS, R_THINGS, R_ROOT, R_N
};
static const char *const colors[] = {"red", "green", "blue"};
static const al_field_desc_t ints_fields[] = {
    FIELD(ints_t, a, R_I8), FIELD(ints_t, b, R_I16), FIELD(ints_t, c, R_I32), FIELD(ints_t, d, R_I64),
};
static const al_field_desc_t uints_fields[] = {
    FIELD(uints_t, a, R_U8), FIELD(uints_t, b, R_U16), FIELD(uints_t, c, R_U32),
    FIELD(uints_t, d, R_U64), FIELD(uints_t, e, R_USIZE),
};
static const al_field_desc_t floats_fields[] = {FIELD(floats_t, f, R_F32), FIELD(floats_t, g, R_F64)};
static const al_field_desc_t inner_fields[] = {
    FIELD(inner_t, i, R_INTS), FIELD(inner_t, u, R_UINTS), FIELD(inner_t, fl, R_FLOATS),
};
static const al_field_desc_t item_fields[] = {
    FIELD(item_t, flag, R_BOOL), FIELD(item_t, color, R_COLOR), FIELD(item_t, h, R_HANDLE),
};
static const al_field_desc_t rich_fields[] = {
    FIELD(rich_t, on, R_BOOL), FIELD(rich_t, inner, R_INNER), FIELD(rich_t, items, R_ITEMS),
    FIELD(rich_t, some, R_OPT_ITEM), FIELD(rich_t, none, R_OPT_ITEM), FIELD(rich_t, real, R_OPT_F64),
    FIELD(rich_t, numbers, R_NUMBERS), FIELD(rich_t, color, R_COLOR), FIELD(rich_t, things, R_THINGS),
};
#define SCALAR(K, T) {.kind = K, .size = sizeof(T), .align = _Alignof(T), .is_copy = 1}
#define STRUCT(T, F, copy) {.kind = AL_K_STRUCT, .size = sizeof(T), .align = _Alignof(T), \
    .is_copy = copy, .count = sizeof(F) / sizeof(F[0]), .fields = F}
static const al_type_desc_t rich_types[R_N] = {
    [R_BOOL] = SCALAR(AL_K_BOOL, bool), [R_I8] = SCALAR(AL_K_I8, int8_t),
    [R_I16] = SCALAR(AL_K_I16, int16_t), [R_I32] = SCALAR(AL_K_I32, int32_t),
    [R_I64] = SCALAR(AL_K_I64, int64_t), [R_U8] = SCALAR(AL_K_U8, uint8_t),
    [R_U16] = SCALAR(AL_K_U16, uint16_t), [R_U32] = SCALAR(AL_K_U32, uint32_t),
    [R_U64] = SCALAR(AL_K_U64, uint64_t), [R_USIZE] = SCALAR(AL_K_USIZE, size_t),
    [R_F32] = SCALAR(AL_K_F32, float), [R_F64] = SCALAR(AL_K_F64, double),
    [R_COLOR] = {.kind = AL_K_ENUM, .size = 4, .align = 4, .is_copy = 1, .count = 3,
                 .variants = colors},
    [R_HANDLE] = {.kind = AL_K_HANDLE, .size = 8, .align = 4, .is_copy = 1, .elem = R_ITEM},
    [R_INTS] = STRUCT(ints_t, ints_fields, 1),
    [R_UINTS] = STRUCT(uints_t, uints_fields, 1),
    [R_FLOATS] = STRUCT(floats_t, floats_fields, 1),
    [R_INNER] = STRUCT(inner_t, inner_fields, 1),
    [R_ITEM] = STRUCT(item_t, item_fields, 1),
    [R_ITEMS] = {.kind = AL_K_ARRAY, .size = sizeof(item_t[3]), .align = _Alignof(item_t),
                 .is_copy = 1, .elem = R_ITEM, .count = 3},
    [R_OPT_ITEM] = {.kind = AL_K_OPTION, .size = sizeof(opt_item_t), .align = _Alignof(opt_item_t),
                    .is_copy = 1, .elem = R_ITEM, .payload_offset = offsetof(opt_item_t, value)},
    [R_OPT_F64] = {.kind = AL_K_OPTION, .size = sizeof(opt_f64_t), .align = _Alignof(opt_f64_t),
                   .is_copy = 1, .elem = R_F64, .payload_offset = offsetof(opt_f64_t, value)},
    [R_NUMBERS] = {.kind = AL_K_ARENA, .size = sizeof(al_arena_t), .align = 8, .elem = R_U64},
    [R_THINGS] = {.kind = AL_K_ARENA, .size = sizeof(al_arena_t), .align = 8, .elem = R_ITEM},
    [R_ROOT] = STRUCT(rich_t, rich_fields, 0),
};

static float f32_bits(uint32_t bits) { float f; memcpy(&f, &bits, 4); return f; }
static double f64_bits(uint64_t bits) { double f; memcpy(&f, &bits, 8); return f; }

static void build_rich(al_domain_t *d, rich_t *s)
{
    memset(s, 0x5A, sizeof(*s)); /* padding is garbage */
    s->on = true;
    s->inner.i = (ints_t){INT8_MIN, -2, INT32_MAX, INT64_MIN};
    s->inner.u = (uints_t){UINT8_MAX, 0xbeef, 0xdeadbeefu, UINT64_MAX - 1, (size_t)1 << 40};
    s->inner.fl.f = f32_bits(0x7fc12345u);
    s->inner.fl.g = -0.0;
    for (uint32_t i = 0; i < 3; i++)
        s->items[i] = (item_t){i == 1, i, {100 + i, 2 * i + 1}};
    s->some.tag = 1;
    s->some.value = (item_t){false, 2, {7, 9}};
    s->none.tag = 0;
    s->real.tag = 1;
    s->real.value = f64_bits(0x7ff80000000abcdeull);
    s->color = 1;

    al_arena_init_in(&s->numbers, sizeof(uint64_t), _Alignof(uint64_t));
    al_handle_t h[12];
    for (uint64_t i = 0; i < 10; i++) {
        uint64_t v = i * 0x0101010101010101ull;
        CHECK(al_arena_alloc_in(d, &s->numbers, &v, sizeof(v), &h[i]));
    }
    CHECK(s->numbers.cap == 16);
    /* Retire slot 5, then free 1, 7, 3: free list 3 -> 7 -> 1. */
    s->numbers.gens[5] = RETIRED - 1;
    CHECK(al_arena_free_in(&s->numbers, (al_handle_t){5, RETIRED - 1}));
    CHECK(al_arena_free_in(&s->numbers, h[1]));
    CHECK(al_arena_free_in(&s->numbers, h[7]));
    CHECK(al_arena_free_in(&s->numbers, h[3]));
    /* Reuse 3 once more so it has a higher generation, and free it again. */
    uint64_t v = 33;
    al_handle_t again;
    CHECK(al_arena_alloc_in(d, &s->numbers, &v, sizeof(v), &again) && again.index == 3);
    CHECK(al_arena_free_in(&s->numbers, again));

    al_arena_init_in(&s->things, sizeof(item_t), _Alignof(item_t));
    for (uint32_t i = 0; i < 6; i++) {
        item_t it = {i & 1, i % 3, {i, i + 1}};
        CHECK(al_arena_alloc_in(d, &s->things, &it, sizeof(it), &h[i]));
    }
    CHECK(al_arena_free_in(&s->things, h[0]));
    CHECK(al_arena_free_in(&s->things, h[4]));
    s->things.gens[2] = RETIRED - 1;
    CHECK(al_arena_free_in(&s->things, (al_handle_t){2, RETIRED - 1}));
    /* Poison free-slot tails and spare slots. */
    for (uint32_t i = 0; i < s->things.cap; i++) {
        if (!(s->things.gens[i] & 1u))
            memset((unsigned char *)al_arena_slot(&s->things, i) + 4, 0xA5, s->things.stride - 4);
    }
}

static char *dump(const al_type_desc_t *types, uint32_t type, const void *state)
{
    al_json_t j = {0};
    al_reflect_page_t page;
    al_reflect_options_t opts = {0, 1000, SIZE_MAX};
    CHECK(al_reflect_write(types, type, state, &opts, &j, &page));
    const char *data = al_json_data(&j);
    char *copy = data ? strdup(data) : NULL;
    al_json_destroy(&j);
    return copy;
}

static void test_round_trip(void)
{
    al_domain_t *d = al_domain_create(0);
    CHECK(d != NULL);
    if (!d) return;
    rich_t s;
    build_rich(d, &s);
    const char *why = NULL;
    CHECK(al_reflect_validate(rich_types, R_ROOT, &s, &why));
    al_alstate_anchor_t anchor = {"riscv64gc-unknown-linux-gnu", 42, 9, 123456789, hash3, hash1};
    al_alstate_error_t err;
    buf_t first = {0}, second = {0};
    CHECK(encode(rich_types, R_ROOT, &s, &anchor, &first, &err));
    void *state = NULL;
    al_domain_t *dd = NULL;
    CHECK(decode_mem(first.data, first.len, &anchor, rich_types, R_ROOT, NULL, &state, &dd, &err));
    if (!state || !dd) {
        free(first.data);
        al_domain_destroy(d);
        return;
    }
    rich_t *r = state;
    CHECK(al_reflect_validate(rich_types, R_ROOT, r, &why));
    CHECK(al_domain_count(dd) == 5);
    CHECK(encode(rich_types, R_ROOT, r, &anchor, &second, &err));
    CHECK(first.len == second.len && !memcmp(first.data, second.data, first.len));

    uint32_t fbits;
    uint64_t dbits;
    memcpy(&fbits, &r->inner.fl.f, 4);
    CHECK(fbits == 0x7fc12345u);
    CHECK(r->inner.fl.g == 0.0 && signbit(r->inner.fl.g));
    memcpy(&dbits, &r->real.value, 8);
    CHECK(dbits == 0x7ff80000000abcdeull);
    CHECK(r->none.tag == 0 && r->none.value.color == 0 && r->none.value.h.gen == 0);
    CHECK(r->numbers.cap == s.numbers.cap && r->numbers.high == s.numbers.high &&
          r->numbers.len == s.numbers.len && r->numbers.free_head == s.numbers.free_head);
    CHECK(r->things.cap == s.things.cap && r->things.free_head == s.things.free_head);

    char *a = dump(rich_types, R_ROOT, &s), *b = dump(rich_types, R_ROOT, r);
    CHECK(a && b && !strcmp(a, b));
    free(a);
    free(b);

    for (int i = 0; i < 3; i++) {
        uint64_t v = 1000 + (uint64_t)i;
        al_handle_t x, y;
        CHECK(al_arena_alloc_in(d, &s.numbers, &v, sizeof(v), &x));
        CHECK(al_arena_alloc_in(dd, &r->numbers, &v, sizeof(v), &y));
        CHECK(x.index == y.index && x.gen == y.gen);
        item_t it = {true, 2, {1, 1}};
        CHECK(al_arena_alloc_in(d, &s.things, &it, sizeof(it), &x));
        CHECK(al_arena_alloc_in(dd, &r->things, &it, sizeof(it), &y));
        CHECK(x.index == y.index && x.gen == y.gen);
    }
    CHECK(encode(rich_types, R_ROOT, &s, &anchor, &first, &err));
    CHECK(encode(rich_types, R_ROOT, r, &anchor, &second, &err));
    CHECK(first.len == second.len && !memcmp(first.data, second.data, first.len));

    free(first.data);
    free(second.data);
    al_domain_destroy(dd);
    al_domain_destroy(d);
}

/* ---- 7. Single-byte mutations of the golden payload ----------------------------- */

static void test_mutations(void)
{
    unsigned char good[GOLDEN_LEN], f[GOLDEN_LEN];
    golden_expected(good);
    al_alstate_anchor_t anchor = golden_anchor();
    unsigned decoded = 0, rejected = 0;
    for (size_t at = PAYLOAD_OFF; at < PAYLOAD_OFF + PAYLOAD_LEN; at++) {
        for (unsigned v = 0; v < 256; v++) {
            if (v == good[at]) continue;
            memcpy(f, good, GOLDEN_LEN);
            f[at] = (unsigned char)v;
            fix_crc(f, GOLDEN_LEN);
            void *state;
            al_domain_t *dd;
            al_alstate_error_t err = {0};
            al_alstate_decode_opts_t opts = {.mem_limit = (v & 1) ? 4096 : 0};
            if (decode_mem(f, GOLDEN_LEN, &anchor, golden_types, G_ROOT, &opts, &state, &dd, &err)) {
                const char *why = NULL;
                CHECK(al_reflect_validate(golden_types, G_ROOT, state, &why));
                buf_t out = {0};
                CHECK(encode(golden_types, G_ROOT, state, &anchor, &out, &err));
                CHECK(out.len == GOLDEN_LEN && !memcmp(out.data, f, GOLDEN_LEN));
                free(out.data);
                al_domain_destroy(dd);
                ++decoded;
            } else {
                CHECK(err.code && (!strcmp(err.code, "E_CHECKPOINT_INVALID") ||
                                   !strcmp(err.code, "E_OOM")));
                ++rejected;
            }
        }
    }
    CHECK(decoded > 0 && rejected > 0);
}

int main(void)
{
    memset(hash1, '1', 64);
    memset(hash2, '2', 64);
    memset(hash3, 'a', 64);
    test_sha256();
    test_crc32();
    test_golden();
    test_negative();
    test_quota();
    test_round_trip();
    test_mutations();
#if defined(__LP64__) && defined(__x86_64__) && defined(__linux__) && defined(__gnu_linux__)
    CHECK(al_alstate_host_target() && !strcmp(al_alstate_host_target(), target));
#else
    CHECK(al_alstate_host_target() == NULL);
#endif
    if (failures) fprintf(stderr, "test_alstate: %d failure(s)\n", failures);
    return failures != 0;
}
