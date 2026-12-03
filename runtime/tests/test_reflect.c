#define _XOPEN_SOURCE 700
#include "agentlang_reflect.h"

#include <assert.h>
#include <math.h>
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
