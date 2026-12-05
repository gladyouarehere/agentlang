#define _XOPEN_SOURCE 700
#include "agentlang_reflect.h"

#include <stdlib.h>
#include <string.h>

static bool write_handle(al_json_t *j, al_handle_t h)
{
    return al_json_object_begin(j) && al_json_key(j, "index") && al_json_u64(j, h.index) &&
           al_json_key(j, "gen") && al_json_u64(j, h.gen) && al_json_object_end(j);
}

typedef struct {
    const al_type_desc_t *types;
    al_reflect_options_t opts;
    al_json_t *json;
    al_reflect_page_t *page;
} writer;

static void window(writer *w, size_t total, size_t *skip, size_t *take)
{
    size_t offset = 0, limit = AL_REFLECT_DEFAULTS.limit;
    if (!w->page->has_total) {
        w->page->has_total = true;
        w->page->total = total;
        offset = w->opts.offset;
        limit = w->opts.limit;
    }
    if (w->opts.unpaged) {
        *skip = 0;
        *take = total;
        return;
    }
    *skip = offset < total ? offset : total;
    *take = limit < total - *skip ? limit : total - *skip;
    if (*take < total) w->page->truncated = true;
}

/* A62: lowercase hex of bytes [skip, skip + take). */
static bool write_hex(al_json_t *j, const al_bytes_t *b, size_t skip, size_t take)
{
    static const char digits[] = "0123456789abcdef";
    if (!take) return al_json_string_n(j, "", 0);
    char *text = malloc(take * 2);
    if (!text) return false;
    for (size_t i = 0; i < take; i++) {
        uint8_t v = b->data[skip + i];
        text[2 * i] = digits[v >> 4];
        text[2 * i + 1] = digits[v & 15u];
    }
    bool ok = al_json_string_n(j, text, take * 2);
    free(text);
    return ok;
}

static bool write_value(writer *w, uint32_t type, const unsigned char *p, size_t depth)
{
    const al_type_desc_t *t = &w->types[type];
    al_json_t *j = w->json;
    size_t skip = 0, take = 0;
    if (t->kind == AL_K_ARRAY) window(w, t->count, &skip, &take);
    if (t->kind == AL_K_ARENA) window(w, ((const al_arena_t *)p)->len, &skip, &take);
    if (t->kind == AL_K_BYTES) window(w, ((const al_bytes_t *)p)->len, &skip, &take);
    if (!depth && (t->kind == AL_K_STRUCT || t->kind == AL_K_ARRAY || t->kind == AL_K_ARENA ||
                   t->kind == AL_K_BYTES ||
                   (t->kind == AL_K_OPTION && *p == 1))) {
        w->page->truncated = true;
        return al_json_null(j);
    }
    switch (t->kind) {
    case AL_K_BOOL: return *p <= 1 && al_json_bool(j, *p != 0);
#define NUMBER(kind, ctype, put) case kind: { ctype v; memcpy(&v, p, sizeof(v)); return put(j, v); }
    NUMBER(AL_K_I8, int8_t, al_json_i64)
    NUMBER(AL_K_I16, int16_t, al_json_i64)
    NUMBER(AL_K_I32, int32_t, al_json_i64)
    NUMBER(AL_K_I64, int64_t, al_json_i64)
    NUMBER(AL_K_U8, uint8_t, al_json_u64)
    NUMBER(AL_K_U16, uint16_t, al_json_u64)
    NUMBER(AL_K_U32, uint32_t, al_json_u64)
    case AL_K_USIZE:
    NUMBER(AL_K_U64, uint64_t, al_json_u64)
    NUMBER(AL_K_F32, float, al_json_f32)
    NUMBER(AL_K_F64, double, al_json_f64)
#undef NUMBER
    case AL_K_ENUM: {
        uint32_t v;
        memcpy(&v, p, sizeof(v));
        return v < t->count && al_json_string(j, t->variants[v]);
    }
    case AL_K_HANDLE: {
        al_handle_t h;
        memcpy(&h, p, sizeof(h));
        return write_handle(j, h);
    }
    case AL_K_OPTION:
        if (*p == 0) return al_json_null(j);
        return *p == 1 && al_json_object_begin(j) && al_json_key(j, "some") &&
               write_value(w, t->elem, p + t->payload_offset, depth - 1) && al_json_object_end(j);
    case AL_K_STRUCT:
        if (!al_json_object_begin(j)) return false;
        for (uint32_t i = 0; i < t->count; i++) {
            const al_field_desc_t *f = &t->fields[i];
            if (!al_json_key(j, f->name) || !write_value(w, f->type, p + f->offset, depth - 1))
                return false;
        }
        return al_json_object_end(j);
    case AL_K_ARRAY:
        if (!al_json_array_begin(j)) return false;
        for (size_t i = skip; i < skip + take; i++) {
            if (!write_value(w, t->elem, p + i * w->types[t->elem].size, depth - 1)) return false;
        }
        return al_json_array_end(j);
    case AL_K_ARENA: {
        const al_arena_t *a = (const al_arena_t *)p;
        if (!(al_json_object_begin(j) && al_json_key(j, "len") && al_json_u64(j, a->len) &&
              al_json_key(j, "slots") && al_json_u64(j, a->high) && al_json_key(j, "items") &&
              al_json_array_begin(j))) return false;
        for (uint32_t i = 0; take && i < a->high; i++) {
            if (!(a->gens[i] & 1)) continue;
            if (skip) { --skip; continue; }
            if (!(al_json_object_begin(j) && al_json_key(j, "handle") &&
                  write_handle(j, (al_handle_t){i, a->gens[i]}) && al_json_key(j, "value") &&
                  write_value(w, t->elem, al_arena_slot(a, i), depth - 1) && al_json_object_end(j)))
                return false;
            --take;
        }
        return al_json_array_end(j) && al_json_object_end(j);
    }
    case AL_K_BYTES: {
        const al_bytes_t *b = (const al_bytes_t *)p;
        return al_json_object_begin(j) && al_json_key(j, "len") && al_json_u64(j, b->len) &&
               al_json_key(j, "hex") && write_hex(j, b, skip, take) && al_json_object_end(j);
    }
    default: return false;
    }
}

bool al_reflect_write(const al_type_desc_t *types, uint32_t type, const void *ptr,
                      const al_reflect_options_t *opts, al_json_t *json, al_reflect_page_t *page)
{
    *page = (al_reflect_page_t){0};
    writer w = {types, opts ? *opts : AL_REFLECT_DEFAULTS, json, page};
    return write_value(&w, type, ptr, w.opts.depth);
}

static bool ident_start(char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
}

static bool digit(char c) { return c >= '0' && c <= '9'; }

static bool path_error(al_path_error_t *e, const char *reason)
{
    e->reason = reason;
    return false;
}

/* Unwrap only on descent: asking for an option itself returns the option. */
static bool descend(const al_type_desc_t *types, uint32_t *type, const unsigned char **p,
                    al_path_error_t *e)
{
    while (types[*type].kind == AL_K_OPTION) {
        if (**p == 0) { e->code = "E_PATH_NONE"; return path_error(e, "option is None"); }
        if (**p != 1) return path_error(e, "invalid option tag");
        *p += types[*type].payload_offset;
        *type = types[*type].elem;
    }
    return true;
}

bool al_reflect_resolve(const al_type_desc_t *types, uint32_t type_count, uint32_t type,
                        const void *root, const char *path, uint32_t *type_out,
                        const void **ptr_out, al_path_error_t *e)
{
    const unsigned char *p = root;
    *e = (al_path_error_t){.code = "E_PATH_INVALID"};
    while (*path) {
        const char *name = path;
        e->segment = name;
        e->segment_len = strcspn(name, ".");
        if (!ident_start(*path)) return path_error(e, "expected field name");
        while (ident_start(*path) || digit(*path)) ++path;
        size_t n = (size_t)(path - name);
        if (!descend(types, &type, &p, e)) return false;
        const al_type_desc_t *t = &types[type];
        if (t->kind == AL_K_STRUCT) {
            uint32_t i = 0;
            while (i < t->count && !(strlen(t->fields[i].name) == n &&
                   !memcmp(t->fields[i].name, name, n))) ++i;
            if (i == t->count) {
                e->fields = t->fields; e->field_count = t->count;
                return path_error(e, "unknown field");
            }
            p += t->fields[i].offset;
            type = t->fields[i].type;
        } else if (t->kind == AL_K_HANDLE) {
            if (n == 3 && !memcmp(name, "gen", 3)) p += offsetof(al_handle_t, gen);
            else if (!(n == 5 && !memcmp(name, "index", 5)))
                return path_error(e, "handle fields are index and gen");
            for (type = 0; type < type_count && types[type].kind != AL_K_U32; type++) {}
            if (type == type_count) return path_error(e, "missing u32 type descriptor");
        } else return path_error(e, "value has no fields");
        while (*path == '[') {
            ++path;
            if (!digit(*path)) return path_error(e, "expected unsigned index");
            size_t index = 0;
            do {
                size_t d = (size_t)(*path++ - '0');
                if (index > (SIZE_MAX - d) / 10) return path_error(e, "index overflow");
                index = index * 10 + d;
            } while (digit(*path));
            if (*path++ != ']') return path_error(e, "expected closing bracket");
            if (!descend(types, &type, &p, e)) return false;
            t = &types[type];
            if (t->kind == AL_K_ARRAY) {
                e->bound = t->count;
                if (index >= t->count) return path_error(e, "array index out of range");
                p += index * types[t->elem].size;
            } else if (t->kind == AL_K_ARENA) {
                const al_arena_t *a = (const al_arena_t *)p;
                e->bound = a->high;
                if (index >= a->high) return path_error(e, "slot index out of range");
                if (!(a->gens[index] & 1)) return path_error(e, "slot is not occupied");
                p = al_arena_slot(a, (uint32_t)index);
            } else return path_error(e, "value is not indexable");
            type = t->elem;
        }
        if (!*path) break;
        if (*path++ != '.' || !*path) return path_error(e, "expected dot and field name");
    }
    *type_out = type;
    *ptr_out = p;
    *e = (al_path_error_t){0};
    return true;
}

bool al_reflect_walk_owned(const al_type_desc_t *types, uint32_t type, const void *ptr,
                           al_arena_visitor arena, al_bytes_visitor bytes, void *user)
{
    const al_type_desc_t *t = &types[type];
    const unsigned char *p = ptr;
    if (t->is_copy) return true;
    switch (t->kind) {
    case AL_K_ARENA: return !arena || arena(ptr, t->elem, user);
    case AL_K_BYTES: return !bytes || bytes(ptr, user);
    case AL_K_ARRAY:
        for (uint32_t i = 0; i < t->count; i++) {
            if (!al_reflect_walk_owned(types, t->elem, p + (size_t)i * types[t->elem].size,
                                       arena, bytes, user)) return false;
        }
        break;
    case AL_K_STRUCT:
        for (uint32_t i = 0; i < t->count; i++) {
            const al_field_desc_t *f = &t->fields[i];
            if (!al_reflect_walk_owned(types, f->type, p + f->offset, arena, bytes, user))
                return false;
        }
        break;
    }
    return true;
}

bool al_reflect_walk_arenas(const al_type_desc_t *types, uint32_t type, const void *ptr,
                            al_arena_visitor visit, void *user)
{
    return al_reflect_walk_owned(types, type, ptr, visit, NULL, user);
}

typedef struct {
    const unsigned char *src;
    unsigned char *dst;
    al_domain_t *domain;
} clone_ctx;

static bool clone_arena(const al_arena_t *arena, uint32_t elem, void *user)
{
    (void)elem;
    clone_ctx *ctx = user;
    size_t offset = (size_t)((const unsigned char *)arena - ctx->src);
    return al_arena_clone_in(ctx->domain, arena, (al_arena_t *)(ctx->dst + offset));
}

static bool clone_bytes(const al_bytes_t *bytes, void *user)
{
    clone_ctx *ctx = user;
    size_t offset = (size_t)((const unsigned char *)bytes - ctx->src);
    return al_bytes_clone_in(ctx->domain, bytes, (al_bytes_t *)(ctx->dst + offset));
}

bool al_reflect_clone(const al_type_desc_t *types, uint32_t type, const void *src,
                      void *dst, al_domain_t *dst_domain)
{
    clone_ctx ctx = {src, dst, dst_domain};
    memcpy(dst, src, types[type].size);
    return al_reflect_walk_owned(types, type, src, clone_arena, clone_bytes, &ctx);
}

static const char *invalid(const al_type_desc_t *types, uint32_t type, const unsigned char *p)
{
    const al_type_desc_t *t = &types[type];
    switch (t->kind) {
    case AL_K_BOOL: return *p > 1 ? "invalid bool" : NULL;
    case AL_K_OPTION:
        if (*p > 1) return "invalid option tag";
        return *p ? invalid(types, t->elem, p + t->payload_offset) : NULL;
    case AL_K_ENUM: {
        uint32_t v;
        memcpy(&v, p, sizeof(v));
        return v >= t->count ? "invalid enum discriminant" : NULL;
    }
    case AL_K_STRUCT:
        for (uint32_t i = 0; i < t->count; i++) {
            const al_field_desc_t *f = &t->fields[i];
            const char *why = invalid(types, f->type, p + f->offset);
            if (why) return why;
        }
        break;
    case AL_K_ARRAY:
        for (uint32_t i = 0; i < t->count; i++) {
            const char *why = invalid(types, t->elem, p + (size_t)i * types[t->elem].size);
            if (why) return why;
        }
        break;
    case AL_K_ARENA: {
        const al_arena_t *a = (const al_arena_t *)p;
        al_arena_t layout;
        al_arena_init_in(&layout, types[t->elem].size, types[t->elem].align);
        if (a->align != layout.align || a->stride != layout.stride || (!a->stride && a->cap))
            return "invalid slot layout";
        if (a->cap == UINT32_MAX || a->len > a->high || a->high > a->cap) return "invalid counts";
        if ((a->cap != 0) != (a->slots != NULL) || (a->cap != 0) != (a->gens != NULL) ||
            (uintptr_t)a->slots % a->align || (uintptr_t)a->gens % _Alignof(uint32_t))
            return "invalid arena buffers";
        uint32_t live = 0, reusable = 0;
        for (uint32_t i = 0; i < a->high; i++) {
            uint32_t gen = a->gens[i];
            if (!gen || gen == UINT32_MAX) return "invalid generation";
            if (gen & 1) {
                ++live;
                const char *why = invalid(types, t->elem, al_arena_slot(a, i));
                if (why) return why;
            } else if (gen != UINT32_MAX - 1) ++reusable;
        }
        if (a->len != live) return "incorrect occupied count";
        for (uint32_t i = a->high; i < a->cap; i++) {
            if (a->gens[i]) return "used generation beyond high";
        }
        /* A repeated link cannot reach NIL. Counting also catches omitted slots. */
        for (uint32_t i = a->free_head; i != AL_ARENA_NIL;) {
            if (!reusable || i >= a->high || (a->gens[i] & 1) || a->gens[i] == UINT32_MAX - 1)
                return "invalid free list";
            --reusable;
            memcpy(&i, al_arena_slot(a, i), sizeof(i));
        }
        if (reusable) return "incomplete free list";
        break;
    }
    case AL_K_BYTES: {
        const al_bytes_t *b = (const al_bytes_t *)p;
        if (b->len > b->cap) return "byte length exceeds capacity";
        if ((b->cap != 0) != (b->data != NULL)) return "invalid byte buffer";
        break;
    }
    }
    return NULL;
}

bool al_reflect_validate(const al_type_desc_t *types, uint32_t type, const void *ptr,
                         const char **reason)
{
    *reason = invalid(types, type, ptr);
    return *reason == NULL;
}
