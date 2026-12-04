#define _XOPEN_SOURCE 700
#include "agentlang_reflect.h"

#include <assert.h>
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

typedef struct { uint8_t tag; al_handle_t value; } option_handle;
typedef struct { uint32_t mode; uint8_t visible; } point;
typedef struct { al_arena_t arenas[2]; option_handle focus; point grid[2][2]; } state;
enum { U32, BOOL, MODE, POINT, HANDLE, OPTION, ARENA, ARENAS, ROW, GRID, STATE, N_TYPES };
#define FIELD(T, member, index) {#member, index, offsetof(T, member)}
static const al_field_desc_t pf[] = {FIELD(point, mode, MODE), FIELD(point, visible, BOOL)};
static const al_field_desc_t sf[] = {FIELD(state, arenas, ARENAS), FIELD(state, focus, OPTION),
                                     FIELD(state, grid, GRID)};
static const char *const modes[] = {"idle", "busy"};
static const al_type_desc_t types[] = {
    [U32] = {.kind=AL_K_U32, .size=4, .align=4, .is_copy=1},
    [BOOL] = {.kind=AL_K_BOOL, .size=1, .align=1, .is_copy=1},
    [MODE] = {.kind=AL_K_ENUM, .size=4, .align=4, .count=2, .variants=modes, .is_copy=1},
    [POINT] = {.kind=AL_K_STRUCT, .size=sizeof(point), .align=_Alignof(point), .count=2, .fields=pf, .is_copy=1},
    [HANDLE] = {.kind=AL_K_HANDLE, .size=sizeof(al_handle_t), .elem=POINT, .is_copy=1},
    [OPTION] = {.kind=AL_K_OPTION, .size=sizeof(option_handle), .elem=HANDLE, .is_copy=1,
                .payload_offset=offsetof(option_handle, value)},
    [ARENA] = {.kind=AL_K_ARENA, .size=sizeof(al_arena_t), .elem=POINT},
    [ARENAS] = {.kind=AL_K_ARRAY, .size=sizeof(al_arena_t[2]), .elem=ARENA, .count=2},
    [ROW] = {.kind=AL_K_ARRAY, .size=sizeof(point[2]), .elem=POINT, .count=2, .is_copy=1},
    [GRID] = {.kind=AL_K_ARRAY, .size=sizeof(point[2][2]), .elem=ROW, .count=2, .is_copy=1},
    [STATE] = {.kind=AL_K_STRUCT, .size=sizeof(state), .count=3, .fields=sf},
};

static al_reflect_page_t dump(const al_type_desc_t *table, uint32_t type, const void *value,
                              const al_reflect_options_t *opts, const char *expected)
{
    al_json_t j = {0};
    al_reflect_page_t page;
    assert(al_reflect_write(table, type, value, opts, &j, &page));
    assert(!strcmp(al_json_data(&j), expected));
    al_json_doc_t doc = {0};
    al_json_error_t error;
    assert(al_json_parse(&doc, al_json_data(&j), strlen(expected), &error));
    al_json_doc_destroy(&doc);
    al_json_destroy(&j);
    return page;
}

static void primitives(void)
{
#define SCALAR(K, T, V, text) dump(&(al_type_desc_t){.kind=K}, 0, &(T){V}, NULL, text)
    SCALAR(AL_K_BOOL, uint8_t, 0, "false");
    SCALAR(AL_K_I8, int8_t, -128, "-128");
    SCALAR(AL_K_I16, int16_t, -32768, "-32768");
    SCALAR(AL_K_I32, int32_t, INT32_MIN, "-2147483648");
    SCALAR(AL_K_I64, int64_t, INT64_MIN, "-9223372036854775808");
    SCALAR(AL_K_U8, uint8_t, UINT8_MAX, "255");
    SCALAR(AL_K_U16, uint16_t, UINT16_MAX, "65535");
    SCALAR(AL_K_U32, uint32_t, UINT32_MAX, "4294967295");
    SCALAR(AL_K_U64, uint64_t, UINT64_MAX, "18446744073709551615");
    SCALAR(AL_K_USIZE, size_t, SIZE_MAX, "18446744073709551615");
    SCALAR(AL_K_F32, float, INFINITY, "\"Infinity\"");
    SCALAR(AL_K_F64, double, NAN, "\"NaN\"");
#undef SCALAR
}

static al_path_error_t lookup(const state *s, const char *path, uint32_t wanted, const void *addr)
{
    uint32_t type;
    const void *p;
    al_path_error_t e;
    assert(al_reflect_resolve(types, N_TYPES, STATE, s, path, &type, &p, &e) == (addr != NULL));
    if (addr) assert(p == addr && type == wanted);
    else assert(e.reason && e.segment);
    return e;
}

static void paths(state *s)
{
    const point *last = al_arena_slot(&s->arenas[0], 3);
    lookup(s, "", STATE, s);
    lookup(s, "grid[1][0].mode", MODE, &s->grid[1][0].mode);
    lookup(s, "arenas[0][3].visible", BOOL, &last->visible);
    lookup(s, "focus", OPTION, &s->focus);
    lookup(s, "focus.gen", U32, &s->focus.value.gen);
    lookup(s, "focus.index", U32, &s->focus.value.index);
    s->focus.tag = 0;
    assert(!strcmp(lookup(s, "focus.gen", 0, NULL).code, "E_PATH_NONE"));
    s->focus.tag = 1;
    al_path_error_t e = lookup(s, "grid[0][0].typo", 0, NULL);
    assert(!strcmp(e.code, "E_PATH_INVALID") && !strcmp(e.reason, "unknown field"));
    assert(e.segment_len == 4 && !strncmp(e.segment, "typo", 4) && e.fields == pf && e.field_count == 2);
    assert(lookup(s, "arenas[0][4]", 0, NULL).bound == 4);
    assert(lookup(s, "grid[2]", 0, NULL).bound == 2);
    assert(!strcmp(lookup(s, "arenas[0][1]", 0, NULL).reason, "slot is not occupied"));
    const char *bad[] = {".grid", "grid.", "grid[", "grid[]", "grid[-1]", "grid[0", "grid[0]x",
                         "grid[18446744073709551616]", "focus.nope", "focus.gen[0]", "focus.gen.x"};
    for (size_t i = 0; i < sizeof(bad)/sizeof(*bad); ++i)
        assert(!strcmp(lookup(s, bad[i], 0, NULL).code, "E_PATH_INVALID"));
}

static void validate_state(state *s, bool expected)
{
    const char *reason;
    assert(al_reflect_validate(types, STATE, s, &reason) == expected);
    assert((reason == NULL) == expected);
}

static void corruptions(state *s)
{
    al_arena_t *a = &s->arenas[0];
    point *pt = al_arena_slot(a, 0);
#define CORRUPT(field, bad) do { uint32_t saved = (field); (field) = (bad); \
    validate_state(s, false); (field) = saved; } while (0)
    CORRUPT(s->grid[1][1].mode, 2);
    CORRUPT(pt->visible, 2);
    CORRUPT(s->focus.tag, 2);
    CORRUPT(a->len, a->high + 1);
    CORRUPT(a->len, 0);
    CORRUPT(a->high, a->cap + 1);
    CORRUPT(a->stride, 1);
    CORRUPT(a->gens[2], 0);
    CORRUPT(a->gens[a->high], 1);
    CORRUPT(a->free_head, AL_ARENA_NIL);
    CORRUPT(a->free_head, a->high);
    CORRUPT(a->free_head, 0);
    CORRUPT(a->gens[a->free_head], UINT32_MAX - 1);
#undef CORRUPT
    void *slot = al_arena_slot(a, a->free_head);
    uint32_t next;
    memcpy(&next, slot, sizeof(next));
    memcpy(slot, &a->free_head, sizeof(next));
    validate_state(s, false);
    memcpy(slot, &next, sizeof(next));
    validate_state(s, true);
}

static void page_checks(const state *s)
{
    const al_arena_t *a = &s->arenas[0];
    al_reflect_options_t opt = AL_REFLECT_DEFAULTS;
    opt.limit = 0;
    const char *empty = "{\"len\":3,\"slots\":4,\"items\":[]}";
    al_reflect_page_t page = dump(types, ARENA, a, &opt, empty);
    assert(page.has_total && page.total == 3 && page.truncated);
    opt.offset = 2; opt.limit = SIZE_MAX;
    page = dump(types, ARENA, a, &opt, "{\"len\":3,\"slots\":4,\"items\":[{\"handle\":{\"index\":3,\"gen\":1},\"value\":{\"mode\":\"busy\",\"visible\":true}}]}");
    assert(page.total == 3 && page.truncated);
    opt.offset = SIZE_MAX;
    page = dump(types, ARENA, a, &opt, empty);
    assert(page.total == 3 && page.truncated);
    opt = AL_REFLECT_DEFAULTS; opt.depth = 1;
    page = dump(types, STATE, s, &opt, "{\"arenas\":null,\"focus\":null,\"grid\":null}");
    assert(page.truncated);
    page = dump(types, OPTION, &s->focus, NULL, "{\"some\":{\"index\":3,\"gen\":1}}");
    assert(!page.truncated && !page.has_total);
    dump(types, OPTION, &(option_handle){0}, NULL, "null");
    dump(types, GRID, s->grid, NULL, "[[{\"mode\":\"idle\",\"visible\":false},{\"mode\":\"idle\",\"visible\":false}],[{\"mode\":\"idle\",\"visible\":false},{\"mode\":\"idle\",\"visible\":false}]]");
}

static void nested_options(void)
{
    typedef struct { uint8_t tag; option_handle v[2]; } optional_row;
    enum { O_ROW = N_TYPES, HANDLES, WRAPPER, TABLE_SIZE };
    al_type_desc_t table[TABLE_SIZE];
    memcpy(table, types, sizeof(types));
    table[O_ROW] = (al_type_desc_t){.kind=AL_K_OPTION, .elem=HANDLES, .size=sizeof(optional_row),
                                    .payload_offset=offsetof(optional_row, v), .is_copy=1};
    table[HANDLES] = (al_type_desc_t){.kind=AL_K_ARRAY, .elem=OPTION, .count=2,
                                      .size=sizeof(option_handle[2]), .is_copy=1};
    al_field_desc_t field = {"row", O_ROW, 0};
    table[WRAPPER] = (al_type_desc_t){.kind=AL_K_STRUCT, .fields=&field, .count=1,
                                      .size=sizeof(optional_row), .is_copy=1};
    optional_row row = {1, {{0, {0, 0}}, {1, {23, 9}}}}, copy;
    const void *p;
    uint32_t type;
    al_path_error_t e;
    const char *why;
    assert(al_reflect_resolve(table, TABLE_SIZE, WRAPPER, &row, "row[1].index", &type, &p, &e));
    assert(type == U32 && p == &row.v[1].value.index);
    assert(!al_reflect_resolve(table, TABLE_SIZE, WRAPPER, &row, "row[0].gen", &type, &p, &e));
    assert(!strcmp(e.code, "E_PATH_NONE"));
    assert(al_reflect_clone(table, WRAPPER, &row, &copy, NULL)); /* all Copy */
    copy.v[1].tag = 2;
    assert(!al_reflect_validate(table, WRAPPER, &copy, &why));
    assert(al_reflect_validate(table, WRAPPER, &row, &why));
    dump(table, WRAPPER, &row, NULL, "{\"row\":{\"some\":[null,{\"some\":{\"index\":23,\"gen\":9}}]}}");
}

/* §8.7: all three nonfinite strings, for f32 and f64, at the root and nested. */
static void nonfinite_floats(void)
{
#define SCALAR(K, T, V, text) dump(&(al_type_desc_t){.kind=K}, 0, &(T){V}, NULL, text)
    SCALAR(AL_K_F64, double, -INFINITY, "\"-Infinity\"");
    SCALAR(AL_K_F32, float, -INFINITY, "\"-Infinity\"");
    SCALAR(AL_K_F64, double, INFINITY, "\"Infinity\"");
    SCALAR(AL_K_F32, float, NAN, "\"NaN\"");
    SCALAR(AL_K_F64, double, -NAN, "\"NaN\"");
    SCALAR(AL_K_F32, float, -NAN, "\"NaN\"");
    SCALAR(AL_K_F64, double, -DBL_MAX, "-1.7976931348623157e+308");
#undef SCALAR
    typedef struct { double neg, pos, nan, zero; float fneg; } floats;
    enum { F64, F32, FLOATS, ROW3, OPT, T_N };
    typedef struct { uint8_t tag; double v; } opt_f64;
    static const al_field_desc_t ff[] = {FIELD(floats, neg, F64), FIELD(floats, pos, F64),
                                         FIELD(floats, nan, F64), FIELD(floats, zero, F64),
                                         FIELD(floats, fneg, F32)};
    const al_type_desc_t table[T_N] = {
        [F64] = {.kind=AL_K_F64, .size=8, .align=8, .is_copy=1},
        [F32] = {.kind=AL_K_F32, .size=4, .align=4, .is_copy=1},
        [FLOATS] = {.kind=AL_K_STRUCT, .size=sizeof(floats), .align=_Alignof(floats), .count=5,
                    .fields=ff, .is_copy=1},
        [ROW3] = {.kind=AL_K_ARRAY, .size=sizeof(double[3]), .elem=F64, .count=3, .is_copy=1},
        [OPT] = {.kind=AL_K_OPTION, .size=sizeof(opt_f64), .elem=F64, .is_copy=1,
                 .payload_offset=offsetof(opt_f64, v)},
    };
    floats f = {-INFINITY, INFINITY, NAN, -0.0, -INFINITY};
    al_reflect_page_t page = dump(table, FLOATS, &f, NULL,
        "{\"neg\":\"-Infinity\",\"pos\":\"Infinity\",\"nan\":\"NaN\",\"zero\":-0,\"fneg\":\"-Infinity\"}");
    assert(!page.truncated && !page.has_total);
    dump(table, ROW3, (double[3]){-INFINITY, 0.5, INFINITY}, NULL, "[\"-Infinity\",0.5,\"Infinity\"]");
    dump(table, OPT, &(opt_f64){1, -INFINITY}, NULL, "{\"some\":\"-Infinity\"}");
}

/* Appends n arena items {"handle":{"index":i,"gen":1},"value":i} for i in [first, first+n). */
static size_t append_items(char *out, size_t at, size_t cap, uint32_t first, uint32_t n)
{
    for (uint32_t i = first; i < first + n; i++) {
        int k = snprintf(out + at, cap - at, "%s{\"handle\":{\"index\":%u,\"gen\":1},\"value\":%u}",
                         i == first ? "" : ",", (unsigned)i, (unsigned)i);
        assert(k > 0 && (size_t)k < cap - at);
        at += (size_t)k;
    }
    return at;
}

/* §8.7 paging: the reflect.window oracle fixture, default bound 64 and the
 * requested window applied to the first container only. */
static void window_checks(void)
{
    enum { WU32 = N_TYPES, WARENA, WPAIR, WROW5, WOUTER, WT_N };
    typedef struct { al_arena_t a[2]; } pair;
    typedef struct { uint32_t row[5]; al_arena_t inner; } outer;
    al_type_desc_t table[WT_N];
    memcpy(table, types, sizeof(types));
    static const al_field_desc_t of[] = {FIELD(outer, row, WROW5), FIELD(outer, inner, WARENA)};
    table[WU32] = (al_type_desc_t){.kind=AL_K_U32, .size=4, .align=4, .is_copy=1};
    table[WARENA] = (al_type_desc_t){.kind=AL_K_ARENA, .size=sizeof(al_arena_t), .elem=WU32};
    table[WPAIR] = (al_type_desc_t){.kind=AL_K_ARRAY, .size=sizeof(pair), .elem=WARENA, .count=2};
    table[WROW5] = (al_type_desc_t){.kind=AL_K_ARRAY, .size=sizeof(uint32_t[5]), .elem=WU32,
                                    .count=5, .is_copy=1};
    table[WOUTER] = (al_type_desc_t){.kind=AL_K_STRUCT, .size=sizeof(outer), .count=2, .fields=of};
    al_domain_t *d = al_domain_create(0);
    assert(d);

    /* Oracle fixture: occupied 0/2/7, high 9, cap 16. */
    al_arena_t sparse;
    al_arena_init_in(&sparse, 4, 4);
    for (uint32_t i = 0; i < 9; i++) {
        al_handle_t h;
        uint32_t v = 10 * i;
        assert(al_arena_alloc_in(d, &sparse, &v, sizeof(v), &h));
        assert(h.index == i && h.gen == 1);
    }
    static const uint32_t freed[] = {1, 3, 4, 5, 6, 8};
    for (size_t i = 0; i < sizeof(freed)/sizeof(*freed); i++)
        assert(al_arena_free_in(&sparse, (al_handle_t){freed[i], 1}));
    assert(sparse.len == 3 && sparse.high == 9 && sparse.cap == 16);
    al_reflect_options_t opt = AL_REFLECT_DEFAULTS;
    opt.offset = 1; opt.limit = 1;
    al_reflect_page_t page = dump(table, WARENA, &sparse, &opt,
        "{\"len\":3,\"slots\":9,\"items\":[{\"handle\":{\"index\":2,\"gen\":1},\"value\":20}]}");
    assert(page.has_total && page.total == 3 && page.truncated);
    opt.offset = 2;
    page = dump(table, WARENA, &sparse, &opt,
        "{\"len\":3,\"slots\":9,\"items\":[{\"handle\":{\"index\":7,\"gen\":1},\"value\":70}]}");
    assert(page.has_total && page.total == 3 && page.truncated);
    opt.offset = 0; opt.limit = 0;
    page = dump(table, WARENA, &sparse, &opt, "{\"len\":3,\"slots\":9,\"items\":[]}");
    assert(page.total == 3 && page.truncated);
    opt.offset = 3; opt.limit = 1;
    page = dump(table, WARENA, &sparse, &opt, "{\"len\":3,\"slots\":9,\"items\":[]}");
    assert(page.total == 3 && page.truncated);
    const char *all = "{\"len\":3,\"slots\":9,\"items\":[{\"handle\":{\"index\":0,\"gen\":1},\"value\":0},"
                      "{\"handle\":{\"index\":2,\"gen\":1},\"value\":20},"
                      "{\"handle\":{\"index\":7,\"gen\":1},\"value\":70}]}";
    page = dump(table, WARENA, &sparse, NULL, all);
    assert(page.has_total && page.total == 3 && !page.truncated);

    /* Array neighbors of the same window. */
    uint32_t row[5] = {5, 6, 7, 8, 9};
    opt.offset = 1; opt.limit = 2;
    page = dump(table, WROW5, row, &opt, "[6,7]");
    assert(page.has_total && page.total == 5 && page.truncated);
    opt.offset = 4; opt.limit = 1;
    page = dump(table, WROW5, row, &opt, "[9]");
    assert(page.total == 5 && page.truncated);

    /* Default bound: exactly 64 items fit, the 65th is cut. */
    enum { BIG = 70, TEXT = 8192 };
    al_arena_t big;
    al_arena_init_in(&big, 4, 4);
    for (uint32_t i = 0; i < BIG; i++) {
        al_handle_t h;
        assert(al_arena_alloc_in(d, &big, &i, sizeof(i), &h));
    }
    static char expected[TEXT];
    size_t at = (size_t)snprintf(expected, TEXT, "{\"len\":%d,\"slots\":%d,\"items\":[", BIG, BIG);
    at = append_items(expected, at, TEXT, 0, 64);
    snprintf(expected + at, TEXT - at, "]}");
    page = dump(table, WARENA, &big, NULL, expected);
    assert(page.has_total && page.total == BIG && page.truncated);
    opt = AL_REFLECT_DEFAULTS;
    page = dump(table, WARENA, &big, &opt, expected);
    assert(page.total == BIG && page.truncated);
    /* The requested limit replaces the default for the first container. */
    opt.limit = 66;
    at = (size_t)snprintf(expected, TEXT, "{\"len\":%d,\"slots\":%d,\"items\":[", BIG, BIG);
    at = append_items(expected, at, TEXT, 0, 66);
    snprintf(expected + at, TEXT - at, "]}");
    page = dump(table, WARENA, &big, &opt, expected);
    assert(page.total == BIG && page.truncated);
    opt.offset = 6; opt.limit = 64;
    at = (size_t)snprintf(expected, TEXT, "{\"len\":%d,\"slots\":%d,\"items\":[", BIG, BIG);
    at = append_items(expected, at, TEXT, 6, 64);
    snprintf(expected + at, TEXT - at, "]}");
    page = dump(table, WARENA, &big, &opt, expected);
    assert(page.total == BIG && page.truncated);

    /* First container only: the window selects arenas[1]; arenas[1] itself gets
     * offset 0 and the default bound 64, and total describes the outer array. */
    pair p = {{sparse, big}};
    opt.offset = 1; opt.limit = 1;
    at = (size_t)snprintf(expected, TEXT, "[{\"len\":%d,\"slots\":%d,\"items\":[", BIG, BIG);
    at = append_items(expected, at, TEXT, 0, 64);
    snprintf(expected + at, TEXT - at, "]}]");
    page = dump(table, WPAIR, &p, &opt, expected);
    assert(page.has_total && page.total == 2 && page.truncated);
    /* The sparse arena nested second is not offset by the first container's window. */
    opt.offset = 0; opt.limit = 1;
    p.a[0] = big; p.a[1] = sparse;
    at = (size_t)snprintf(expected, TEXT, "[{\"len\":%d,\"slots\":%d,\"items\":[", BIG, BIG);
    at = append_items(expected, at, TEXT, 0, 64);
    snprintf(expected + at, TEXT - at, "]}]");
    page = dump(table, WPAIR, &p, &opt, expected);
    assert(page.total == 2 && page.truncated);
    opt.offset = 1; opt.limit = 5;
    at = (size_t)snprintf(expected, TEXT, "[%s]", all);
    page = dump(table, WPAIR, &p, &opt, expected);
    assert(page.total == 2 && page.truncated);
    /* Under a struct, the first container in declaration order takes the window
     * (row), the later arena gets the default window and is not cut. */
    outer o;
    memcpy(o.row, row, sizeof(row));
    o.inner = sparse;
    opt.offset = 2; opt.limit = 1;
    at = (size_t)snprintf(expected, TEXT, "{\"row\":[7],\"inner\":%s}", all);
    page = dump(table, WOUTER, &o, &opt, expected);
    assert(page.has_total && page.total == 5 && page.truncated);
    /* A later container beyond the default bound still truncates the page. */
    o.inner = big;
    opt.offset = 0; opt.limit = 5;
    at = (size_t)snprintf(expected, TEXT, "{\"row\":[5,6,7,8,9],\"inner\":{\"len\":%d,\"slots\":%d,\"items\":[", BIG, BIG);
    at = append_items(expected, at, TEXT, 0, 64);
    snprintf(expected + at, TEXT - at, "]}}");
    page = dump(table, WOUTER, &o, &opt, expected);
    assert(page.total == 5 && page.truncated);
    /* Unpaged output lifts the bound for every container. */
    opt = AL_REFLECT_UNPAGED;
    at = (size_t)snprintf(expected, TEXT, "{\"row\":[5,6,7,8,9],\"inner\":{\"len\":%d,\"slots\":%d,\"items\":[", BIG, BIG);
    at = append_items(expected, at, TEXT, 0, BIG);
    snprintf(expected + at, TEXT - at, "]}}");
    page = dump(table, WOUTER, &o, &opt, expected);
    assert(page.total == 5 && !page.truncated);

    al_arena_destroy_in(d, &sparse);
    al_arena_destroy_in(d, &big);
    assert(al_domain_bytes(d) == 0 && al_domain_count(d) == 0);
    al_domain_destroy(d);
}

static void maximum_state_limit(void)
{
    typedef struct { uint8_t a[65], b[65]; } rows;
    const al_field_desc_t fields[] = {FIELD(rows, a, 1), FIELD(rows, b, 1)};
    const al_type_desc_t table[] = {
        {.kind=AL_K_U8, .size=1},
        {.kind=AL_K_ARRAY, .elem=0, .count=65, .size=65},
        {.kind=AL_K_STRUCT, .fields=fields, .count=2, .size=sizeof(rows)},
    };
    al_reflect_options_t opts = AL_REFLECT_DEFAULTS;
    opts.limit = SIZE_MAX;
    al_reflect_page_t page;
    al_json_t j = {0};
    assert(al_reflect_write(table, 2, &(rows){0}, &opts, &j, &page));
    assert(page.has_total && page.total == 65 && page.truncated);
    al_json_doc_t doc = {0};
    assert(al_json_parse(&doc, al_json_data(&j), al_json_size(&j), NULL));
    for (size_t i = 0; i < 2; i++) {
        const al_json_value_t *row = al_json_get(&doc, al_json_root(&doc), fields[i].name);
        assert(al_json_kind(row) == AL_JSON_ARRAY);
        size_t n = 0;
        for (const al_json_value_t *v = al_json_first(row); v; v = al_json_next(row, v)) n++;
        assert(n == (i == 0 ? 65u : 64u));
    }
    al_json_doc_destroy(&doc);
    al_json_destroy(&j);
}

typedef struct {
    const al_arena_t *seen[8];
    uint32_t elems[8];
    size_t n, stop_after;
} visit_log;

static bool record_arena(const al_arena_t *arena, uint32_t elem, void *user)
{
    visit_log *log = user;
    assert(log->n < 8);
    log->seen[log->n] = arena;
    log->elems[log->n] = elem;
    return ++log->n != log->stop_after;
}

/* §7.7: the visitor reports every arena exactly once, in declaration and index
 * order, with its element type, and never descends into Copy values. */
static void visitor_order(const state *s)
{
    visit_log log = {.n = 0};
    assert(al_reflect_walk_arenas(types, STATE, s, record_arena, &log));
    assert(log.n == 2);
    assert(log.seen[0] == &s->arenas[0] && log.seen[1] == &s->arenas[1]);
    assert(log.elems[0] == POINT && log.elems[1] == POINT);

    typedef struct { uint32_t tag; al_arena_t pts; } inner;
    typedef struct { al_arena_t first; inner in[2]; point grid[2][2]; al_arena_t last; } nested;
    enum { VU32 = N_TYPES, VARENA_U32, VINNER, VINNERS, VNESTED, VT_N };
    static const al_field_desc_t inf[] = {FIELD(inner, tag, VU32), FIELD(inner, pts, ARENA)};
    static const al_field_desc_t nf[] = {FIELD(nested, first, VARENA_U32), FIELD(nested, in, VINNERS),
                                         FIELD(nested, grid, GRID), FIELD(nested, last, VARENA_U32)};
    al_type_desc_t table[VT_N];
    memcpy(table, types, sizeof(types));
    table[VU32] = (al_type_desc_t){.kind=AL_K_U32, .size=4, .align=4, .is_copy=1};
    table[VARENA_U32] = (al_type_desc_t){.kind=AL_K_ARENA, .size=sizeof(al_arena_t), .elem=VU32};
    table[VINNER] = (al_type_desc_t){.kind=AL_K_STRUCT, .size=sizeof(inner), .count=2, .fields=inf};
    table[VINNERS] = (al_type_desc_t){.kind=AL_K_ARRAY, .size=sizeof(inner[2]), .elem=VINNER, .count=2};
    table[VNESTED] = (al_type_desc_t){.kind=AL_K_STRUCT, .size=sizeof(nested), .count=4, .fields=nf};
    nested v;
    memset(&v, 0, sizeof(v));
    al_arena_init_in(&v.first, 4, 4);
    al_arena_init_in(&v.in[0].pts, sizeof(point), _Alignof(point));
    al_arena_init_in(&v.in[1].pts, sizeof(point), _Alignof(point));
    al_arena_init_in(&v.last, 4, 4);
    const al_arena_t *order[] = {&v.first, &v.in[0].pts, &v.in[1].pts, &v.last};
    const uint32_t elems[] = {VU32, POINT, POINT, VU32};
    for (int pass = 0; pass < 2; pass++) {
        log = (visit_log){.n = 0};
        assert(al_reflect_walk_arenas(table, VNESTED, &v, record_arena, &log));
        assert(log.n == 4);
        for (size_t i = 0; i < 4; i++)
            assert(log.seen[i] == order[i] && log.elems[i] == elems[i]);
    }
    /* A visitor that refuses stops the walk at once. */
    log = (visit_log){.n = 0, .stop_after = 2};
    assert(!al_reflect_walk_arenas(table, VNESTED, &v, record_arena, &log));
    assert(log.n == 2 && log.seen[1] == order[1]);
    /* Copy-only values report nothing. */
    log = (visit_log){.n = 0};
    assert(al_reflect_walk_arenas(table, GRID, s->grid, record_arena, &log) && log.n == 0);
}

typedef struct { void *keep[16]; size_t n; } keep_list;

static bool collect_buffers(const al_arena_t *arena, uint32_t elem, void *user)
{
    (void)elem;
    keep_list *k = user;
    assert(k->n + 2 <= 16);
    k->keep[k->n++] = arena->slots;
    k->keep[k->n++] = arena->gens;
    return true;
}

/* §7.7: a clone is charged to its own domain; reclaiming with the visitor keeps
 * exactly its buffers, and releasing the domain leaves the source intact. */
static void clone_domain_release(const state *s, const al_domain_t *source_domain)
{
    size_t source_bytes = al_domain_bytes(source_domain);
    size_t source_count = al_domain_count(source_domain);
    al_domain_t *d = al_domain_create(0);
    assert(d);
    state copy;
    assert(al_reflect_clone(types, STATE, s, &copy, d));
    size_t clone_bytes = 0;
    for (size_t i = 0; i < 2; i++)
        clone_bytes += (size_t)s->arenas[i].cap * (s->arenas[i].stride + sizeof(uint32_t));
    assert(al_domain_count(d) == 4 && al_domain_bytes(d) == clone_bytes);
    validate_state(&copy, true);

    /* An abandoned allocation is reclaimed; the clone's referenced buffers stay. */
    void *stray = al_domain_alloc(d, 100, 8);
    assert(stray && al_domain_count(d) == 5);
    keep_list k = {.n = 0};
    assert(al_reflect_walk_arenas(types, STATE, &copy, collect_buffers, &k) && k.n == 4);
    assert(al_domain_retain_only(d, k.keep, k.n) == 1);
    assert(al_domain_count(d) == 4 && al_domain_bytes(d) == clone_bytes);
    validate_state(&copy, true);

    /* Releasing everything brings the tally to zero without touching the source. */
    assert(al_domain_retain_only(d, NULL, 0) == 4);
    assert(al_domain_count(d) == 0 && al_domain_bytes(d) == 0);
    al_domain_destroy(d);
    assert(al_domain_bytes(source_domain) == source_bytes);
    assert(al_domain_count(source_domain) == source_count);
    validate_state((state *)s, true);

    /* Destroying a populated clone domain directly also frees it (ASan-checked). */
    d = al_domain_create(0);
    assert(d && al_reflect_clone(types, STATE, s, &copy, d));
    assert(al_domain_count(d) == 4);
    al_domain_destroy(d);

    /* A clone that fails part-way leaves a domain that is still destroyable. */
    d = al_domain_create(clone_bytes - 1);
    assert(d && !al_reflect_clone(types, STATE, s, &copy, d));
    assert(al_domain_bytes(d) < clone_bytes);
    al_domain_destroy(d);
    validate_state((state *)s, true);
}

int main(void)
{
    nested_options();
    primitives();
    state s = {0}, copy;
    al_domain_t *d = al_domain_create(0), *d2 = al_domain_create(0);
    assert(d && d2);
    al_handle_t h[4];
    point pt = {1, 1};
    for (size_t i = 0; i < 2; i++) {
        al_arena_init_in(&s.arenas[i], sizeof(pt), _Alignof(point));
        for (size_t k = 0; k < 4; k++)
            assert(al_arena_alloc_in(d, &s.arenas[i], &pt, sizeof(pt), &h[k]));
        assert(al_arena_free_in(&s.arenas[i], h[1]));
    }
    s.focus = (option_handle){1, h[3]};
    paths(&s);
    corruptions(&s);
    page_checks(&s);
    nonfinite_floats();
    window_checks();
    maximum_state_limit();
    visitor_order(&s);
    clone_domain_release(&s, d);
    assert(al_reflect_clone(types, STATE, &s, &copy, d2));
    assert(al_domain_count(d2) == 4);
    for (size_t i = 0; i < 2; i++) {
        assert(copy.arenas[i].gens != s.arenas[i].gens && copy.arenas[i].slots != s.arenas[i].slots);
        ((point *)al_arena_slot(&copy.arenas[i], 0))->mode = 0;
        assert(((point *)al_arena_slot(&s.arenas[i], 0))->mode == 1);
        al_handle_t x, y;
        assert(al_arena_alloc_in(d2, &copy.arenas[i], &pt, sizeof(pt), &x));
        assert(!al_arena_live(&s.arenas[i], x));
        assert(al_arena_alloc_in(d, &s.arenas[i], &pt, sizeof(pt), &y));
        assert(x.index == 1 && x.gen == 3 && x.index == y.index && x.gen == y.gen);
    }
    validate_state(&copy, true);
    al_domain_t *small = al_domain_create(al_domain_bytes(d) - 1);
    state failed;
    assert(small && !al_reflect_clone(types, STATE, &s, &failed, small));
    al_domain_destroy(small);
    validate_state(&s, true);
    al_domain_destroy(d2);
    al_domain_destroy(d);
    return 0;
}
