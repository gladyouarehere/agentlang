#ifndef AGENTLANG_JSON_H
#define AGENTLANG_JSON_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Start with {0}. A failed operation poisons the writer until destroy.
 * Float formatting assumes the host has not changed the C numeric locale
 * or the default IEEE-754 rounding mode (nearest, ties to even). */
typedef struct {
    char *buffer;
    size_t len, cap;
    unsigned char *stack;
    size_t depth, stack_cap;
    bool started, failed;
} al_json_t;

void al_json_destroy(al_json_t *w);
/* NULL/0 until a complete document exists. Data is owned by the writer. */
const char *al_json_data(const al_json_t *w);
size_t al_json_size(const al_json_t *w);
bool al_json_object_begin(al_json_t *w);
bool al_json_object_end(al_json_t *w);
bool al_json_array_begin(al_json_t *w);
bool al_json_array_end(al_json_t *w);
bool al_json_key(al_json_t *w, const char *key);
bool al_json_key_n(al_json_t *w, const char *key, size_t len);
bool al_json_string(al_json_t *w, const char *value);
bool al_json_string_n(al_json_t *w, const char *value, size_t len);
bool al_json_i64(al_json_t *w, int64_t value);
bool al_json_u64(al_json_t *w, uint64_t value);
bool al_json_f32(al_json_t *w, float value);
bool al_json_f64(al_json_t *w, double value);
bool al_json_bool(al_json_t *w, bool value);
bool al_json_null(al_json_t *w);
/* Insert a trusted fragment containing exactly one encoded JSON value. */
bool al_json_raw(al_json_t *w, const char *fragment, size_t len);

/* AL_JSON_MAX_INPUT bounds untrusted input such as a request line or a journal
 * record. AL_JSON_MAX_ARTIFACT bounds a document embedded in a loaded artifact
 * (its manifest), which the request limit does not apply to. */
enum { AL_JSON_MAX_DEPTH = 32, AL_JSON_MAX_INPUT = 1024 * 1024, AL_JSON_MAX_ARTIFACT = 64 * 1024 * 1024 };

typedef enum {
    AL_JSON_INVALID, AL_JSON_NULL, AL_JSON_BOOL, AL_JSON_I64, AL_JSON_U64,
    AL_JSON_F64, AL_JSON_STRING, AL_JSON_ARRAY, AL_JSON_OBJECT
} al_json_kind_t;

typedef struct al_json_value al_json_value_t;
typedef struct {
    al_json_value_t *values;
    char *strings;
} al_json_doc_t;

typedef struct {
    size_t offset; /* zero-based byte offset; len denotes end of input */
    const char *message;
} al_json_error_t;

/* Initialize doc with {0}. Parsing replaces it only on success; it does not
 * retain the input. On failure, err (if non-NULL) describes the error. */
bool al_json_parse(al_json_doc_t *doc, const char *bytes, size_t len,
                   al_json_error_t *err);
/* al_json_parse with AL_JSON_MAX_ARTIFACT instead of AL_JSON_MAX_INPUT. */
bool al_json_parse_artifact(al_json_doc_t *doc, const char *bytes, size_t len,
                            al_json_error_t *err);
void al_json_doc_destroy(al_json_doc_t *doc);
const al_json_value_t *al_json_root(const al_json_doc_t *doc);
al_json_kind_t al_json_kind(const al_json_value_t *value);
const al_json_value_t *al_json_first(const al_json_value_t *container);
/* Advance a child of container, or return NULL after its last child. */
const al_json_value_t *al_json_next(const al_json_value_t *container,
                                    const al_json_value_t *child);
/* Look up the first matching member; iteration preserves duplicate names. */
const al_json_value_t *al_json_get(const al_json_doc_t *doc,
                                   const al_json_value_t *object, const char *key);
const al_json_value_t *al_json_get_n(const al_json_doc_t *doc,
                                     const al_json_value_t *object,
                                     const char *key, size_t len);
/* Strings/keys are NUL-terminated but may contain embedded NULs. len is optional. */
const char *al_json_get_string(const al_json_doc_t *doc,
                               const al_json_value_t *value, size_t *len);
const char *al_json_get_key(const al_json_doc_t *doc,
                            const al_json_value_t *value, size_t *len);
bool al_json_get_bool(const al_json_value_t *value, bool *out);
bool al_json_get_i64(const al_json_value_t *value, int64_t *out);
bool al_json_get_u64(const al_json_value_t *value, uint64_t *out);
/* Numbers outside either integer range are rounded to finite binary64 or
 * rejected on overflow. Negative zero is a float; this getter also promotes
 * integers, which may round. Use the integer getters for exact integers. */
bool al_json_get_f64(const al_json_value_t *value, double *out);

#endif
