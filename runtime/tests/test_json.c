#include "agentlang_json.h"

#include <assert.h>
#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static const al_json_value_t *parse(al_json_doc_t *doc, const char *s) {
    assert(al_json_parse(doc, s, strlen(s), NULL));
    return al_json_root(doc);
}

static void writer_and_reader(void) {
    const char text[] = "\0\b\f\n\r\t\x01\x1f\"\\/\xc3\xa9\xf0\x9f\x98\x80"
                        "\xe2\x82" "X\xff\xc0\xaf";
    const char repaired[] = "\0\b\f\n\r\t\x01\x1f\"\\/\xc3\xa9\xf0\x9f\x98\x80"
                            "\xef\xbf\xbd" "X\xef\xbf\xbd\xef\xbf\xbd\xef\xbf\xbd";
    const char expected[] =
        "{\"a\\u0000b\":\"\\u0000\\b\\f\\n\\r\\t\\u0001\\u001f\\\"\\\\/"
        "\xc3\xa9\xf0\x9f\x98\x80\xef\xbf\xbd" "X\xef\xbf\xbd\xef\xbf\xbd\xef\xbf\xbd\","
        "\"values\":[true,false,null,-9223372036854775808,18446744073709551615,"
        "{\"raw\":[]},{},\"NaN\",\"Infinity\",\"-Infinity\"]}";
    al_json_t w = {0};
    assert(!al_json_data(&w));
    assert(al_json_object_begin(&w));
    assert(al_json_key_n(&w, "a\0b", 3));
    assert(al_json_string_n(&w, text, sizeof(text) - 1));
    assert(al_json_key(&w, "values"));
    assert(al_json_array_begin(&w));
    assert(al_json_bool(&w, true));
    assert(al_json_bool(&w, false));
    assert(al_json_null(&w));
    assert(al_json_i64(&w, INT64_MIN));
    assert(al_json_u64(&w, UINT64_MAX));
    const char raw[] = "{\"raw\":[]}";
    assert(al_json_raw(&w, raw, sizeof(raw) - 1));
    assert(al_json_object_begin(&w));
    assert(al_json_object_end(&w));
    assert(al_json_f64(&w, NAN));
    assert(al_json_f64(&w, INFINITY));
    assert(al_json_f32(&w, -INFINITY));
    assert(al_json_array_end(&w));
    assert(!al_json_data(&w));
    assert(al_json_object_end(&w));
    assert(al_json_size(&w) == sizeof(expected) - 1);
    assert(memcmp(al_json_data(&w), expected, sizeof(expected)) == 0);

    al_json_doc_t doc = {0};
    assert(al_json_parse(&doc, al_json_data(&w), al_json_size(&w), NULL));
    al_json_destroy(&w);
    const al_json_value_t *root = al_json_root(&doc);
    assert(al_json_kind(root) == AL_JSON_OBJECT);
    assert(!al_json_get(&doc, root, "a"));
    const al_json_value_t *s = al_json_get_n(&doc, root, "a\0b", 3);
    size_t len;
    const char *key = al_json_get_key(&doc, s, &len);
    assert(key && len == 3 && memcmp(key, "a\0b", 4) == 0);
    const char *decoded = al_json_get_string(&doc, s, &len);
    assert(decoded && len == sizeof(repaired) - 1 && memcmp(decoded, repaired, sizeof(repaired)) == 0);

    const al_json_value_t *array = al_json_get(&doc, root, "values");
    assert(al_json_kind(array) == AL_JSON_ARRAY);
    const al_json_value_t *item = al_json_first(array);
    bool boolean;
    assert(al_json_get_bool(item, &boolean) && boolean);
    item = al_json_next(array, item);
    assert(al_json_get_bool(item, &boolean) && !boolean);
    item = al_json_next(array, item);
    assert(al_json_kind(item) == AL_JSON_NULL);
    item = al_json_next(array, item);
    int64_t i64;
    assert(al_json_get_i64(item, &i64) && i64 == INT64_MIN);
    item = al_json_next(array, item);
    uint64_t u64;
    assert(al_json_get_u64(item, &u64) && u64 == UINT64_MAX);
    item = al_json_next(array, item);
    const al_json_value_t *raw_array = al_json_get(&doc, item, "raw");
    assert(al_json_kind(raw_array) == AL_JSON_ARRAY && !al_json_first(raw_array));
    item = al_json_next(array, item);
    assert(al_json_kind(item) == AL_JSON_OBJECT && !al_json_first(item));
    const char *const specials[] = {"NaN", "Infinity", "-Infinity"};
    for (size_t i = 0; i < sizeof(specials) / sizeof(specials[0]); ++i) {
        item = al_json_next(array, item);
        assert(al_json_kind(item) == AL_JSON_STRING);
        assert(strcmp(al_json_get_string(&doc, item, NULL), specials[i]) == 0);
    }
    assert(!al_json_next(array, item));
    al_json_doc_destroy(&doc);
}

static void floating_point(void) {
    static const struct { double value; const char *text; } doubles[] = {
        {1.23456789012345, "1.23456789012345"},
        {1.234567890123456, "1.234567890123456"},
        {0x1.fffffffffffffp-1, "0.9999999999999999"},
        {0x1.0000000000001p0, "1.0000000000000002"},
        {0.0, "0"}, {-0.0, "-0"},
        {DBL_TRUE_MIN, "5e-324"}, {0x0.0000000000002p-1022, "1e-323"},
        {0x0.fffffffffffffp-1022, "2.225073858507201e-308"},
        {DBL_MIN, "2.2250738585072014e-308"},
        {DBL_MAX, "1.7976931348623157e+308"},
        {0x1p-1017, "7.120236347223045e-307"},
    };
    static const struct { float value; const char *text; } floats[] = {
        {1.23456f, "1.23456"},
        {1.234567f, "1.234567"},
        {1.2345678f, "1.2345678"},
        {0x1.400016p+3f, "10.0000105"},
        {0x1.fffffep-1f, "0.99999994"}, {0x1.000002p0f, "1.0000001"},
        {0.0f, "0"}, {-0.0f, "-0"},
        {FLT_TRUE_MIN, "1e-45"}, {0x1p-148f, "3e-45"},
        {0x1.fffffcp-127f, "1.1754942e-38"},
        {FLT_MIN, "1.1754944e-38"},
        {FLT_MAX, "3.4028235e+38"},
        {-0x1p-96f, "-1.2621775e-29"},
    };
    al_json_t w = {0};
    al_json_doc_t doc = {0};
    for (size_t i = 0; i < sizeof(doubles) / sizeof(doubles[0]); ++i) {
        assert(al_json_f64(&w, doubles[i].value));
        assert(strcmp(al_json_data(&w), doubles[i].text) == 0);
        double actual;
        assert(al_json_get_f64(parse(&doc, al_json_data(&w)), &actual));
        assert(memcmp(&actual, &doubles[i].value, sizeof(actual)) == 0);
        al_json_destroy(&w);
    }
    for (size_t i = 0; i < sizeof(floats) / sizeof(floats[0]); ++i) {
        assert(al_json_f32(&w, floats[i].value));
        assert(strcmp(al_json_data(&w), floats[i].text) == 0);
        float actual = strtof(al_json_data(&w), NULL);
        assert(memcmp(&actual, &floats[i].value, sizeof(actual)) == 0);
        double number;
        assert(al_json_get_f64(parse(&doc, al_json_data(&w)), &number));
        actual = (float)number;
        assert(memcmp(&actual, &floats[i].value, sizeof(actual)) == 0);
        al_json_destroy(&w);
    }
    al_json_doc_destroy(&doc);
}

static void exact_numbers(void) {
    al_json_doc_t doc = {0};
    int64_t i64;
    uint64_t u64;
    double f64;
    assert(al_json_get_i64(parse(&doc, "9007199254740993e0"), &i64) && i64 == INT64_C(9007199254740993));
    assert(al_json_get_i64(parse(&doc, "-92233720368547758080e-1"), &i64) && i64 == INT64_MIN);
    assert(al_json_get_u64(parse(&doc, "18446744073709551615.000"), &u64) && u64 == UINT64_MAX);
    assert(al_json_get_u64(parse(&doc, "9.223372036854775808e18"), &u64) && u64 == (UINT64_C(1) << 63));
    assert(al_json_kind(parse(&doc, "18446744073709551616")) == AL_JSON_F64);
    assert(al_json_get_f64(al_json_root(&doc), &f64) && f64 == 0x1p64);
    assert(al_json_kind(parse(&doc, "-9223372036854775809")) == AL_JSON_F64);
    assert(al_json_get_f64(al_json_root(&doc), &f64) && f64 == -0x1p63);
    assert(al_json_get_f64(parse(&doc, "-1e-99999999999999999999"), &f64) && f64 == 0 && signbit(f64));
    assert(al_json_get_f64(parse(&doc, "-0.000e99999999999999999999"), &f64) && f64 == 0 && signbit(f64));

    const char midpoint[] = "1.00000000000000011102230246251565404236316680908203125";
    assert(al_json_get_f64(parse(&doc, midpoint), &f64) && f64 == 1);
    char above[1024];
    memcpy(above, midpoint, sizeof(midpoint) - 1);
    memset(above + sizeof(midpoint) - 1, '0', sizeof(above) - sizeof(midpoint));
    above[sizeof(above) - 2] = '1';
    above[sizeof(above) - 1] = '\0';
    assert(al_json_get_f64(parse(&doc, above), &f64) && f64 == 0x1.0000000000001p0);
    al_json_doc_destroy(&doc);
}

static void escapes_and_lookup(void) {
    al_json_doc_t doc = {0};
    const al_json_value_t *root = parse(&doc,
        "{\"name\":[0,{\"x\":[]}],\"\\u006eame\":false,"
        "\"\\u00e9\":\"\\\"\\\\\\/\\b\\f\\n\\r\\t\\u0000\\u20ac\\uD800\\uDC00\\uDBFF\\uDFFF\"}");
    const al_json_value_t *name = al_json_get(&doc, root, "name");
    assert(al_json_kind(name) == AL_JSON_ARRAY);
    const al_json_value_t *duplicate = al_json_next(root, name);
    bool boolean;
    assert(al_json_get_bool(duplicate, &boolean) && !boolean);
    const al_json_value_t *s = al_json_get(&doc, root, "\xc3\xa9");
    size_t len;
    const char *text = al_json_get_string(&doc, s, &len);
    const char expected[] = "\"\\/\b\f\n\r\t\0\xe2\x82\xac\xf0\x90\x80\x80\xf4\x8f\xbf\xbf";
    assert(text && len == sizeof(expected) - 1 && memcmp(text, expected, sizeof(expected)) == 0);
    al_json_doc_destroy(&doc);
}

static void malformed_inputs(void) {
    static const struct { const char *text; size_t offset; } cases[] = {
        {"", 0}, {"[", 1}, {"{\"x\":", 5}, {"[] \n x", 5}, {"truefalse", 4}, {"truX", 3},
        {"[1,]", 3}, {"{\"a\":0,}", 7}, {"{\"a\" 1}", 5}, {"[00]", 2}, {"-.", 1}, {"+1", 0},
        {"1.", 2}, {"1e+", 3}, {"1e309", 5}, {"\"\\q\"", 2}, {"\"\\u00x0\"", 5},
        {"\"\\ud800\"", 7}, {"\"\\ud800\\u0000\"", 9}, {"\"\\udc00\"", 3}, {"\"\n\"", 1},
        {"\"\xc0\xaf\"", 1}, {"\"\xe0\x80\x80\"", 1}, {"\"\xed\xa0\x80\"", 1},
        {"\"\xf4\x90\x80\x80\"", 1}, {"\"\xe2\x82", 1}, {"\"\x80\"", 1}, {"\vnull", 0},
    };
    al_json_doc_t doc = {0};
    parse(&doc, "42");
    al_json_error_t err;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        assert(!al_json_parse(&doc, cases[i].text, strlen(cases[i].text), &err));
        assert(err.message && err.offset == cases[i].offset);
    }
    assert(!al_json_parse(&doc, "\"\0\"", 3, &err) && err.offset == 1);
    assert(!al_json_parse(&doc, "true\0null", 9, &err) && err.offset == 4);
    int64_t i64;
    assert(al_json_get_i64(al_json_root(&doc), &i64) && i64 == 42);
    al_json_doc_destroy(&doc);
}

static void reader_limits(void) {
    al_json_doc_t doc = {0};
    al_json_error_t err;
    char nested[2 * (AL_JSON_MAX_DEPTH + 1)];
    memset(nested, '[', AL_JSON_MAX_DEPTH);
    memset(nested + AL_JSON_MAX_DEPTH, ']', AL_JSON_MAX_DEPTH);
    assert(al_json_parse(&doc, nested, 2 * AL_JSON_MAX_DEPTH, NULL));
    memset(nested, '[', AL_JSON_MAX_DEPTH + 1);
    memset(nested + AL_JSON_MAX_DEPTH + 1, ']', AL_JSON_MAX_DEPTH + 1);
    assert(!al_json_parse(&doc, nested, sizeof(nested), &err) && err.offset == AL_JSON_MAX_DEPTH);

    char *bytes = malloc(AL_JSON_MAX_INPUT + 1);
    assert(bytes);
    memset(bytes, ' ', AL_JSON_MAX_INPUT + 1);
    bytes[0] = '[';
    enum { ITEMS = 2048 };
    for (size_t i = 0; i < ITEMS; ++i) {
        bytes[1 + 2 * i] = '1';
        bytes[2 + 2 * i] = ',';
    }
    bytes[2 * ITEMS] = ']';
    assert(al_json_parse(&doc, bytes, AL_JSON_MAX_INPUT, &err));
    const al_json_value_t *array = al_json_root(&doc);
    size_t sum = 0;
    for (const al_json_value_t *v = al_json_first(array); v; v = al_json_next(array, v)) {
        uint64_t number;
        assert(al_json_get_u64(v, &number));
        sum += number;
    }
    assert(sum == ITEMS);
    assert(!al_json_parse(&doc, bytes, AL_JSON_MAX_INPUT + 1, &err) && err.offset == AL_JSON_MAX_INPUT);
    free(bytes);
    al_json_doc_destroy(&doc);
}

static void writer_structure(void) {
    al_json_t w = {0};
    assert(al_json_object_begin(&w));
    assert(al_json_key(&w, "missing value"));
    assert(!al_json_object_end(&w));
    assert(!al_json_null(&w) && !al_json_data(&w));
    al_json_destroy(&w);

    assert(al_json_array_begin(&w));
    assert(!al_json_object_end(&w));
    assert(!al_json_data(&w));
    al_json_destroy(&w);

    assert(al_json_string(&w, "one root"));
    assert(!al_json_bool(&w, false));
    assert(!al_json_data(&w));
    al_json_destroy(&w);
}

int main(void) {
    writer_and_reader();
    floating_point();
    exact_numbers();
    escapes_and_lookup();
    malformed_inputs();
    reader_limits();
    writer_structure();
    return 0;
}
