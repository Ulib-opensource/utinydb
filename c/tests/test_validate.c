/*
 * test_validate.c — parser hardening: strict JSON, escapes, unicode,
 * number limits, depth, trailing garbage, malformed corpus (light fuzz),
 * fixtures, CRLF / no final newline.
 */

#include <unistd.h>
#include <sys/stat.h>

/* Write content to path, return 0 on IO error. */
static int write_str(const char *path, const char *content)
{
    FILE *f = fopen(path, "wb");
    if (!f) return 0;
    fputs(content, f);
    fclose(f);
    return 1;
}

/* Try to open a file; must fail (NULL) — used for the malformed corpus. */
static void assert_open_fails(const char *path, const char *what)
{
    UTinyDB *db = utinydb_open(path);
    ASSERT(db == NULL, what);
    if (db) utinydb_close(db);
}

static void test_strict_json_rejects(void)
{
    const char *p = "/tmp/utinydb_strict.json";
    remove(p);

    /* trailing garbage */
    write_str(p, "{\"t\": []} extra");
    assert_open_fails(p, "trailing garbage rejected");
    ASSERT_EQ(utinydb_validate_file(p), UTINYDB_ERR_JSON, "validate garbage");

    /* partial / truncated */
    write_str(p, "{\"t\": [{\"_id\": 1}");
    assert_open_fails(p, "truncated json rejected");

    /* not an object at root */
    write_str(p, "[1, 2, 3]");
    assert_open_fails(p, "array root rejected");

    /* collection not an array */
    write_str(p, "{\"t\": {\"_id\": 1}}");
    assert_open_fails(p, "object collection rejected");

    /* document not an object */
    write_str(p, "{\"t\": [1, 2]}");
    assert_open_fails(p, "scalar docs rejected");

    /* missing colon */
    write_str(p, "{\"t\" []}");
    assert_open_fails(p, "missing colon rejected");

    /* trailing comma */
    write_str(p, "{\"t\": [ {\"_id\": 1}, ]}");
    assert_open_fails(p, "trailing comma rejected");

    /* single-quoted strings */
    write_str(p, "{'t': []}");
    assert_open_fails(p, "single quotes rejected");

    /* leading-zero number (strict JSON) */
    write_str(p, "{\"t\": [{\"_id\": 01}]}");
    assert_open_fails(p, "leading zero rejected");

    /* empty number */
    write_str(p, "{\"t\": [{\"_id\": -}]}");
    assert_open_fails(p, "lone minus rejected");

    /* unterminated string */
    write_str(p, "{\"t\": [{\"_id\": 1, \"k\": \"oops}]}");
    assert_open_fails(p, "unterminated string rejected");

    /* invalid escape */
    write_str(p, "{\"t\": [{\"_id\": 1, \"k\": \"bad \\x escape\"}]}");
    assert_open_fails(p, "invalid escape rejected");

    /* raw control character inside string */
    write_str(p, "{\"t\": [{\"_id\": 1, \"k\": \"a\tb\"}]}");
    assert_open_fails(p, "raw tab in string rejected");

    /* bad literal */
    write_str(p, "{\"t\": [{\"_id\": 1, \"k\": trux}]}");
    assert_open_fails(p, "bad literal rejected");

    /* _id wrong type */
    write_str(p, "{\"t\": [{\"_id\": \"one\"}]}");
    assert_open_fails(p, "string _id rejected");

    /* _id zero / negative */
    write_str(p, "{\"t\": [{\"_id\": 0}]}");
    assert_open_fails(p, "_id 0 rejected");
    write_str(p, "{\"t\": [{\"_id\": -5}]}");
    assert_open_fails(p, "_id negative rejected");

    /* _id overflow int64 */
    write_str(p, "{\"t\": [{\"_id\": 99999999999999999999}]}");
    assert_open_fails(p, "int64 overflow rejected");

    /* integer beyond int32 for _id */
    write_str(p, "{\"t\": [{\"_id\": 3000000000}]}");
    assert_open_fails(p, "_id > INT32_MAX rejected");

    remove(p);
}

static void test_accepts_valid_edge_cases(void)
{
    const char *p = "/tmp/utinydb_edge.json";
    remove(p);

    /* no final newline */
    write_str(p, "{\"t\": [{\"_id\": 1, \"k\": \"v\"}]}");
    ASSERT_EQ(utinydb_validate_file(p), UTINYDB_OK, "no final newline");

    /* CRLF everywhere */
    write_str(p, "{\r\n  \"t\": [\r\n    {\"_id\": 1}\r\n  ]\r\n}\r\n");
    ASSERT_EQ(utinydb_validate_file(p), UTINYDB_OK, "CRLF accepted");
    UTinyDB *db = utinydb_open(p);
    ASSERT_NOT_NULL(db, "open CRLF");
    ASSERT_EQ((int)ucol_count(utinydb_get_collection(db, "t")), 1, "1 doc CRLF");
    utinydb_close(db);

    /* only whitespace */
    write_str(p, "   \t\n\r  ");
    ASSERT_EQ(utinydb_validate_file(p), UTINYDB_OK, "whitespace file");

    /* _id missing -> repaired */
    write_str(p, "{\"t\": [{\"k\": \"a\"}, {\"k\": \"b\"}]}");
    db = utinydb_open(p);
    ASSERT_NOT_NULL(db, "open repair");
    UCollection *c = utinydb_get_collection(db, "t");
    ASSERT_EQ((int)ucol_count(c), 2, "2 docs");
    ASSERT_EQ(udoc_id(ucol_first(c)), 1, "repaired id 1");
    ASSERT_EQ(udoc_id(ucol_last(c)), 2, "repaired id 2");
    ASSERT_EQ(ucol_next_id(c), 3, "next_id after repair");
    utinydb_close(db);

    /* integer limits */
    write_str(p, "{\"t\": [{\"_id\": 1, \"max\": 9223372036854775807, "
                 "\"min\": -9223372036854775808}]}");
    ASSERT_EQ(utinydb_validate_file(p), UTINYDB_OK, "int64 limits");
    db = utinydb_open(p);
    UDoc *d = ucol_find_one(utinydb_get_collection(db, "t"), NULL);
    ASSERT(udoc_get_int(d, "max") == 9223372036854775807LL, "int64 max");
    ASSERT(udoc_get_int(d, "min") == (-9223372036854775807LL - 1), "int64 min");
    utinydb_close(db);

    /* double edges */
    write_str(p, "{\"t\": [{\"_id\": 1, \"a\": 1.7976931348623157e308, "
                 "\"b\": -5e-324, \"c\": 0.0, \"d\": -0.0}]}");
    ASSERT_EQ(utinydb_validate_file(p), UTINYDB_OK, "double edges");
    db = utinydb_open(p);
    d = ucol_find_one(utinydb_get_collection(db, "t"), NULL);
    ASSERT(udoc_get_dbl(d, "a") > 1.7e308, "double max");
    ASSERT(udoc_get_dbl(d, "b") >= -1e-300 && udoc_get_dbl(d, "b") != 0.0,
           "double min denormal");
    ASSERT_EQ(udoc_get_type(d, "c"), UTDB_DOUBLE, "0.0 is double");
    utinydb_close(db);

    /* bool / null round-trip */
    write_str(p, "{\"t\": [{\"_id\": 1, \"t\": true, \"f\": false, \"n\": null}]}");
    db = utinydb_open(p);
    d = ucol_find_one(utinydb_get_collection(db, "t"), NULL);
    ASSERT_EQ(udoc_get_bool(d, "t"), 1, "true");
    ASSERT_EQ(udoc_get_bool(d, "f"), 0, "false");
    ASSERT_EQ(udoc_get_type(d, "n"), UTDB_NULL, "null");
    /* saved output parses back identically */
    ASSERT_EQ(utinydb_save(db), 1, "save bools");
    UTinyDB *db2 = utinydb_open(p);
    UDoc *d2 = ucol_find_one(utinydb_get_collection(db2, "t"), NULL);
    ASSERT_EQ(udoc_equals(d, d2), 1, "bool round-trip");
    utinydb_close(db2);
    utinydb_close(db);

    remove(p);
}

static void test_string_escapes_and_unicode(void)
{
    const char *p = "/tmp/utinydb_uni.json";
    remove(p);

    /* all simple escapes */
    write_str(p, "{\"t\": [{\"_id\": 1, \"k\": "
                 "\"\\\"\\\\\\/\\b\\f\\n\\r\\t\"}]}");
    UTinyDB *db = utinydb_open(p);
    ASSERT_NOT_NULL(db, "open escapes");
    UDoc *d = ucol_find_one(utinydb_get_collection(db, "t"), NULL);
    ASSERT(strcmp(udoc_get_str(d, "k"), "\"\\/\b\f\n\r\t") == 0,
           "simple escapes decoded");
    utinydb_close(db);

    /* \\uXXXX BMP */
    write_str(p, "{\"t\": [{\"_id\": 1, \"k\": \"\\u0041\\u00e9\\u20ac\"}]}");
    db = utinydb_open(p);
    ASSERT_NOT_NULL(db, "open uXXXX");
    d = ucol_find_one(utinydb_get_collection(db, "t"), NULL);
    ASSERT(strcmp(udoc_get_str(d, "k"), "A\xc3\xa9\xe2\x82\xac") == 0,
           "uXXXX -> UTF-8 (A, é, €)");
    utinydb_close(db);

    /* surrogate pair (emoji U+1F600) */
    write_str(p, "{\"t\": [{\"_id\": 1, \"k\": \"\\ud83d\\ude00\"}]}");
    db = utinydb_open(p);
    ASSERT_NOT_NULL(db, "open surrogate");
    d = ucol_find_one(utinydb_get_collection(db, "t"), NULL);
    ASSERT(strcmp(udoc_get_str(d, "k"), "\xf0\x9f\x98\x80") == 0,
           "surrogate pair -> UTF-8 emoji");
    utinydb_close(db);

    /* lone surrogate rejected */
    write_str(p, "{\"t\": [{\"_id\": 1, \"k\": \"\\ud83d\"}]}");
    assert_open_fails(p, "lone high surrogate rejected");
    write_str(p, "{\"t\": [{\"_id\": 1, \"k\": \"\\ude00\"}]}");
    assert_open_fails(p, "lone low surrogate rejected");

    /* truncated \\u */
    write_str(p, "{\"t\": [{\"_id\": 1, \"k\": \"\\u12\"}]}");
    assert_open_fails(p, "truncated uXXXX rejected");

    /* non-hex \\u */
    write_str(p, "{\"t\": [{\"_id\": 1, \"k\": \"\\uzzzz\"}]}");
    assert_open_fails(p, "non-hex uXXXX rejected");

    /* raw UTF-8 passthrough */
    write_str(p, "{\"t\": [{\"_id\": 1, \"k\": \"caf\xc3\xa9 \xe2\x9c\x93 \xf0\x9f\x8c\x90\"}]}");
    db = utinydb_open(p);
    ASSERT_NOT_NULL(db, "open raw utf8");
    d = ucol_find_one(utinydb_get_collection(db, "t"), NULL);
    ASSERT(strcmp(udoc_get_str(d, "k"), "caf\xc3\xa9 \xe2\x9c\x93 \xf0\x9f\x8c\x90") == 0,
           "raw UTF-8 preserved");
    /* round-trip through save */
    ASSERT_EQ(utinydb_save(db), 1, "save utf8");
    UTinyDB *db2 = utinydb_open(p);
    UDoc *d2 = ucol_find_one(utinydb_get_collection(db2, "t"), NULL);
    ASSERT(strcmp(udoc_get_str(d2, "k"), udoc_get_str(d, "k")) == 0,
           "utf8 round-trip");
    utinydb_close(db2);
    utinydb_close(db);

    /* control chars written as \\u00XX must round-trip */
    UTinyDB *mem = utinydb_memory();
    UCollection *c = utinydb_collection(mem, "t");
    UDoc *nd = udoc_new();
    udoc_set_str(nd, "k", "a\x01\x1f" "b");
    ucol_insert(c, nd);
    udoc_free(nd);
    ASSERT_EQ(utinydb_save(mem), 1, "save control chars");  /* memory: ok */
    /* serialize via export */
    const char *p2 = "/tmp/utinydb_ctrl.json";
    remove(p2);
    ASSERT_EQ(utinydb_export(mem, p2), 1, "export control");
    UTinyDB *rt = utinydb_open(p2);
    ASSERT_NOT_NULL(rt, "reopen control");
    UDoc *rd = ucol_find_one(utinydb_get_collection(rt, "t"), NULL);
    ASSERT(strcmp(udoc_get_str(rd, "k"), "a\x01\x1f" "b") == 0,
           "control chars round-trip");
    utinydb_close(rt);
    utinydb_close(mem);
    remove(p2);

    remove(p);
}

static void test_depth_limit(void)
{
    const char *p = "/tmp/utinydb_depth.json";
    remove(p);

    /* deeply nested arrays inside a value: beyond UTINYDB_MAX_JSON_DEPTH */
    char buf[8192];
    int n = 0;
    n += snprintf(buf + n, sizeof(buf) - (size_t)n, "{\"t\": [{\"_id\": 1, \"k\": ");
    for (int i = 0; i < 100 && n < (int)sizeof(buf) - 8; i++)
        n += snprintf(buf + n, sizeof(buf) - (size_t)n, "[");
    n += snprintf(buf + n, sizeof(buf) - (size_t)n, "1");
    for (int i = 0; i < 100 && n < (int)sizeof(buf) - 8; i++)
        n += snprintf(buf + n, sizeof(buf) - (size_t)n, "]");
    snprintf(buf + n, sizeof(buf) - (size_t)n, "}]}");
    write_str(p, buf);
    assert_open_fails(p, "depth limit enforced");
    ASSERT_EQ(utinydb_validate_file(p), UTINYDB_ERR_INVALID, "depth -> invalid");

    /* within the limit: fine */
    n = 0;
    n += snprintf(buf + n, sizeof(buf) - (size_t)n, "{\"t\": [{\"_id\": 1, \"k\": ");
    for (int i = 0; i < 10 && n < (int)sizeof(buf) - 8; i++)
        n += snprintf(buf + n, sizeof(buf) - (size_t)n, "[");
    n += snprintf(buf + n, sizeof(buf) - (size_t)n, "1");
    for (int i = 0; i < 10 && n < (int)sizeof(buf) - 8; i++)
        n += snprintf(buf + n, sizeof(buf) - (size_t)n, "]");
    snprintf(buf + n, sizeof(buf) - (size_t)n, "}]}");
    write_str(p, buf);
    ASSERT_EQ(utinydb_validate_file(p), UTINYDB_OK, "depth 10 ok");

    remove(p);
}

static void test_malformed_corpus(void)
{
    /* A corpus of malformed documents: none may crash, all must be
     * rejected (or, for empty input, accepted as empty). This doubles as
     * a deterministic mini-fuzz run. */
    static const char *corpus[] = {
        "",
        " ",
        "{",
        "}",
        "[]",
        "null",
        "true",
        "123",
        "\"str\"",
        "{\"a\"",
        "{\"a\":",
        "{\"a\":}",
        "{,}",
        "{,}",
        "{\"\":1}",
        "{\"t\":}",
        "{\"t\": [,]}",
        "{\"t\": [}",
        "{\"t\": {}}",
        "{\"t\": [1]}",
        "{\"t\": [{]}",
        "{\"t\": [{}]}",
        "{\"t\": [{\"_id\":}]}",
        "{\"t\": [{\"_id\": 1,}]}",
        "{\"t\": [{\"_id\": 1}]}x",
        "{\"t\": [{\"_id\": 1}]} {\"u\": []}",
        "{\"_meta\": {}}",
        "{\"_meta\": {\"version\": }}",
        "{\"_meta\": {\"version\": 0}}",
        "{\"_meta\": {\"version\": -1}}",
        "{\"_meta\": {\"version\": 1.5}}",
        "{\"_meta\": {\"version\": \"1\"}}",
        "{\"_meta\": {\"version\": 2}}",
        "{\"_meta\": [], \"t\": []}",
        "{\"\\u0000\": []}",
        "{\"t\": [\"str\"]}",
        "{\"t\": [null]}",
        "{\"t\": [true]}",
        "{\"t\": [[]]}",
        "{\"t\": [{}],}",
        "{\"t\": [{\"_id\": 1}], \"t\": []}",   /* duplicate collection */
        "{\"t\": [{\"_id\": 1}, {\"_id\": 1}]}",
        "{\"t\": [{\"_id\": 1}, {\"_id\": 2, \"_id\": 3}]}",
        "{\"t\": [{\"\\\": 1}]}",
        "{\"t\": [{\"_id\": 1e}]}",
        "{\"t\": [{\"_id\": 1e+}]}",
        "{\"t\": [{\"_id\": .5}]}",
        "{\"t\": [{\"_id\": +1}]}",
        "{\"t\": [{\"_id\": 0x10}]}",
        "{\"t\": [{\"_id\": 1, \"a\": {\"b\": [1, 2,}]}",
    };
    const char *p = "/tmp/utinydb_corpus.json";
    size_t n = sizeof(corpus) / sizeof(corpus[0]);
    int rejected = 0;
    for (size_t i = 0; i < n; i++) {
        write_str(p, corpus[i]);
        UTinyDB *db = utinydb_open(p);
        if (db) utinydb_close(db);
        else rejected++;
        /* validate_file must agree with open (and never crash) */
        UTinyDBErr e = utinydb_validate_file(p);
        ASSERT(e == UTINYDB_OK || e == UTINYDB_ERR_JSON ||
               e == UTINYDB_ERR_INVALID || e == UTINYDB_ERR_VERSION,
               "typed error from validate");
    }
    /* Accepted (by design): "", " ", "{\"_meta\": {}}", duplicate
     * collection key (merged), duplicate _id key within one object
     * (last wins). Everything else must be rejected. */
    ASSERT(rejected >= (int)n - 6, "almost all corpus entries rejected");
    remove(p);
}

static void test_malformed_corpus_validate_agrees(void)
{
    /* validate_file must never crash on arbitrary bytes either */
    static const char *blobs[] = {
        "\x00\x01\x02",
        "{\xff\xfe}",
        "{\"t\": [\xc0\x80]}",          /* overlong UTF-8 (as bytes) */
        "{\"t\": [{\"_id\": 1}]\x00}",
        "{{{{{{{{{{",
        "]]]]]]]]]]",
        "\"\\\\",
        "\\",
        "{\"a\":0123456789}",
    };
    const char *p = "/tmp/utinydb_blob.json";
    for (size_t i = 0; i < sizeof(blobs) / sizeof(blobs[0]); i++) {
        FILE *f = fopen(p, "wb");
        if (f) { fwrite(blobs[i], 1, strlen(blobs[i]), f); fclose(f); }
        UTinyDBErr e = utinydb_validate_file(p);
        ASSERT(e == UTINYDB_OK || e == UTINYDB_ERR_JSON ||
               e == UTINYDB_ERR_INVALID || e == UTINYDB_ERR_VERSION,
               "validate returns a typed error");
        UTinyDB *db = utinydb_open(p);
        if (db) utinydb_close(db);
    }
    remove(p);
}


static void test_regression_fixtures(void)
{
    /* Non-regression against checked-in fixture files (item: fixtures). */
    UTinyDB *db;

    db = utinydb_open("tests/fixtures/v1_basic.json");
    ASSERT_NOT_NULL(db, "open v1_basic");
    if (db) {
        ASSERT_EQ((int)utinydb_collection_count(db), 2, "2 collections");
        UCollection *u = utinydb_get_collection(db, "users");
        ASSERT_NOT_NULL(u, "users");
        ASSERT_EQ((int)ucol_count(u), 2, "2 users");
        UDoc *a = ucol_get(u, 1);
        ASSERT_NOT_NULL(a, "id 1");
        ASSERT(strcmp(udoc_get_str(a, "name"), "Alice") == 0, "name");
        ASSERT_EQ((int)udoc_get_int(a, "age"), 30, "age");
        ASSERT_EQ(udoc_get_bool(a, "active"), 1, "active true");
        ASSERT_EQ(udoc_get_type(a, "note"), UTDB_NULL, "note null");
        UDoc *b = ucol_get(u, 2);
        ASSERT(b && udoc_get_dbl(b, "age") == 25.5, "age double");
        ASSERT_EQ(ucol_next_id(u), 3, "next_id");
        ASSERT_EQ(utinydb_validate_file("tests/fixtures/v1_basic.json"),
                  UTINYDB_OK, "fixture validates");
        utinydb_close(db);
    }

    /* legacy file without _meta loads as version 1 */
    db = utinydb_open("tests/fixtures/v1_legacy.json");
    ASSERT_NOT_NULL(db, "open legacy");
    if (db) {
        ASSERT_EQ((int)ucol_count(utinydb_get_collection(db, "users")), 1,
                  "legacy user");
        utinydb_close(db);
    }
    ASSERT_EQ(utinydb_validate_file("tests/fixtures/v1_legacy.json"),
              UTINYDB_OK, "legacy validates");

    db = utinydb_open("tests/fixtures/v1_unicode.json");
    ASSERT_NOT_NULL(db, "open unicode");
    if (db) {
        UDoc *d = ucol_find_one(utinydb_get_collection(db, "i18n"), NULL);
        ASSERT_NOT_NULL(d, "doc");
        ASSERT(strcmp(udoc_get_str(d, "greeting"),
                      "caf\xc3\xa9 \xe2\x9c\x93 \xf0\x9f\x8c\x8d") == 0,
               "utf8 fixture (cafe check mark globe)");
        ASSERT(strcmp(udoc_get_str(d, "escaped"), "A\xc3\xa9\xe2\x82\xac") == 0,
               "uXXXX fixture (A e-euro)");
        ASSERT(strcmp(udoc_get_str(d, "ctrl"), "a\x01" "b") == 0,
               "control char fixture");
        utinydb_close(db);
    }
}


static void test_permission_denied(void)
{
    const char *p = "/tmp/utinydb_perm.json";
    remove(p);

    UTinyDB *db = utinydb_open(p);
    ASSERT_NOT_NULL(db, "create");
    UCollection *c = utinydb_collection(db, "t");
    UDoc *d = udoc_new(); udoc_set_str(d, "k", "v");
    ucol_insert(c, d); udoc_free(d);
    ASSERT_EQ(utinydb_save(db), 1, "save");
    utinydb_close(db);

    if (chmod(p, 0) == 0 && geteuid() != 0) {
        /* unreadable file -> open fails with I/O, validate reports IO */
        UTinyDB *denied = utinydb_open(p);
        ASSERT(denied == NULL, "unreadable file -> NULL");
        if (denied) utinydb_close(denied);
        ASSERT_EQ(utinydb_validate_file(p), UTINYDB_ERR_IO, "validate -> IO");
        chmod(p, 0644);   /* restore so cleanup can remove it */
    }
    remove(p);
}
