/*
 * test_jsonl.c — Feature: JSONL roundtrip + database import_from
 * (parity with python to_jsonl / from_jsonl / import_from).
 */

#include "utinydb.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* JC = just-check: feeds utest's per-TEST pass/fail */
#define JC(cond, msg)                                                 \
    do {                                                              \
        if (!(cond)) {                                                \
            utest_current_failed = 1;                                 \
            printf("  FAIL %s:%d: %s (%s)\n", __FILE__, __LINE__,      \
                   msg, #cond);                                       \
        }                                                             \
    } while (0)

static const UDoc *get_obj(const UDoc *doc, const char *key)
{
    for (size_t i = 0; i < udoc_field_count(doc); i++) {
        const UField *f = udoc_field_at(doc, i);
        if (strcmp(f->key, key) == 0 && f->value.type == UTDB_OBJECT)
            return f->value.obj_val;
    }
    return NULL;
}

static void write_text(const char *path, const char *text)
{
    FILE *f = fopen(path, "wb");
    if (!f) { printf("  cannot write %s\n", path); exit(1); }
    fputs(text, f);
    fclose(f);
}

static int count_lines(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    int lines = 0, ch, nl = 0;
    while ((ch = fgetc(f)) != EOF) {
        nl = 0;
        if (ch == '\n') { lines++; nl = 1; }
    }
    if (!nl && lines > 0) lines++;  /* last line without newline */
    fclose(f);
    return lines;
}

/* ------------------------------------------------------------ */

static void test_jsonl_roundtrip(void)
{
    printf("test_jsonl_roundtrip\n");
    UTinyDB *db = utinydb_memory();
    UCollection *col = utinydb_collection(db, "users");

    UDoc *a = udoc_new();
    udoc_set_int(a, "age", 33);
    udoc_set_str(a, "name", "alice");
    UDoc *meta = udoc_new();
    udoc_set_int(meta, "visits", 7);
    udoc_set_object(a, "meta", meta);
    ucol_insert(col, a);
    udoc_free(a);

    UDoc *b = udoc_new();
    udoc_set_bool(b, "active", 1);
    ucol_insert(col, b);
    udoc_free(b);

    const char *path = "tmp_jsonl_roundtrip.jsonl";
    JC(ucol_to_jsonl(col, path) == 0, "to_jsonl");
    JC(count_lines(path) == 2, "one line per doc");

    ucol_clear(col);
    JC(col->count == 0, "cleared");

    int n = ucol_from_jsonl(col, path, UTINYDB_IMPORT_MERGE, 1);
    JC(n == 2, "2 rows processed");
    JC(col->count == 2, "docs restored");
    JC(col->next_id == 3, "next_id follows restored ids");

    const UDoc *got = ucol_get(col, 1);
    JC(got != NULL, "id 1 present");
    if (got) {
        JC(udoc_get_int(got, "age") == 33, "age kept");
        const UDoc *meta2 = get_obj(got, "meta");
        JC(meta2 && udoc_get_int(meta2, "visits") == 7,
           "nested doc kept");
    }
    const UDoc *got2 = ucol_get(col, 2);
    JC(got2 && udoc_get_bool(got2, "active") == 1, "id 2 kept");

    remove(path);
    utinydb_close(db);
}

static void test_jsonl_modes(void)
{
    printf("test_jsonl_modes\n");
    const char *rows =
        "{\"_id\": 1, \"x\": 10}\n"
        "{\"_id\": 2, \"x\": 20}\n";
    const char *path = "tmp_jsonl_modes.jsonl";
    write_text(path, rows);

    /* merge: existing id 1 untouched, id 2 skipped */
    UTinyDB *db = utinydb_memory();
    UCollection *col = utinydb_collection(db, "t");
    UDoc *seed = udoc_new();
    udoc_set_int(seed, "x", 999);
    ucol_insert(col, seed);
    udoc_free(seed);   /* gets _id 1 */
    JC(col->docs[0]->_id == 1, "seed has id 1");
    int n = ucol_from_jsonl(col, path, UTINYDB_IMPORT_MERGE, 1);
    JC(n == 2, "merge processes both rows");
    JC(col->count == 2, "merge keeps existing + inserts new");
    JC(udoc_get_int(ucol_get(col, 1), "x") == 999, "merge keeps x");
    JC(udoc_get_int(ucol_get(col, 2), "x") == 20,
       "merge inserts missing id");

    /* upsert: id 1 updated in place, id 2 already there */
    n = ucol_from_jsonl(col, path, UTINYDB_IMPORT_UPSERT, 1);
    JC(n == 2, "upsert processes both rows");
    JC(col->count == 2, "upsert does not duplicate");
    JC(udoc_get_int(ucol_get(col, 1), "x") == 10, "upsert updates");
    JC(udoc_get_int(ucol_get(col, 2), "x") == 20, "upsert keeps id 2");

    /* replace: clears first */
    UDoc *extra = udoc_new();
    udoc_set_int(extra, "x", 12345);
    ucol_insert(col, extra);
    udoc_free(extra);
    JC(col->count == 3, "extra doc added");
    n = ucol_from_jsonl(col, path, UTINYDB_IMPORT_REPLACE, 1);
    JC(n == 2, "replace processes rows");
    JC(col->count == 2, "replace cleared target");
    JC(udoc_get_int(ucol_get(col, 1), "x") == 10,
       "replace reloaded rows");

    /* invalid mode */
    n = ucol_from_jsonl(col, path, (UtImportMode)77, 1);
    JC(n == -1, "invalid mode rejected");
    JC(utinydb_last_error(db) == UTINYDB_ERR_INVALID, "INVALID error");

    remove(path);
    utinydb_close(db);
}

static void test_jsonl_errors(void)
{
    printf("test_jsonl_errors\n");
    UTinyDB *db = utinydb_memory();
    UCollection *col = utinydb_collection(db, "t");

    /* missing file -> I/O error */
    int n = ucol_from_jsonl(col, "tmp_jsonl_does_not_exist.jsonl",
                            UTINYDB_IMPORT_MERGE, 1);
    JC(n == -1, "missing file rejected");
    JC(utinydb_last_error(db) == UTINYDB_ERR_IO, "IO error");

    /* invalid JSON line -> JSON error, nothing applied */
    const char *bad = "tmp_jsonl_bad.jsonl";
    write_text(bad, "{\"_id\": 1, \"ok\": true}\n{not json}\n");
    n = ucol_from_jsonl(col, bad, UTINYDB_IMPORT_MERGE, 1);
    JC(n == -1, "bad line rejected");
    JC(utinydb_last_error(db) == UTINYDB_ERR_JSON, "JSON error");
    JC(col->count == 0, "atomic: nothing applied");
    remove(bad);

    /* non-object line (array) -> JSON error */
    const char *arr = "tmp_jsonl_arr.jsonl";
    write_text(arr, "[1, 2, 3]\n");
    n = ucol_from_jsonl(col, arr, UTINYDB_IMPORT_MERGE, 1);
    JC(n == -1, "array line rejected");
    remove(arr);

    /* blank lines are ignored */
    const char *blank = "tmp_jsonl_blank.jsonl";
    write_text(blank, "\n\n{\"_id\": 5, \"v\": 1}\n\n  \n");
    n = ucol_from_jsonl(col, blank, UTINYDB_IMPORT_MERGE, 1);
    JC(n == 1, "blank lines skipped");
    JC(col->count == 1 && ucol_get(col, 5) != NULL, "row imported");
    remove(blank);

    utinydb_close(db);
}

static void test_jsonl_preserve_id(void)
{
    printf("test_jsonl_preserve_id\n");
    UTinyDB *db = utinydb_memory();
    UCollection *col = utinydb_collection(db, "t");

    const char *path = "tmp_jsonl_ids.jsonl";
    write_text(path,
               "{\"_id\": 42, \"v\": \"kept\"}\n"
               "{\"_id\": 0, \"v\": \"auto\"}\n"
               "{\"v\": \"none\"}\n");

    int n = ucol_from_jsonl(col, path, UTINYDB_IMPORT_MERGE, 1);
    JC(n == 3, "3 rows processed");
    JC(col->count == 3, "3 docs");
    JC(ucol_get(col, 42) != NULL, "given id 42 kept");
    JC(udoc_get_int(ucol_get(col, 42), "_id") == 42,
       "_id field synced");
    /* rows 2 and 3 have no valid id -> auto 43, 44 (python
     * _import_rows: insert(preserve_id=True) keeps only valid ids) */
    JC(col->docs[1]->_id == 43 && col->docs[2]->_id == 44,
       "auto ids continue past 42");
    JC(col->next_id == 45, "next_id past every used id");

    /* next auto insert continues the sequence */
    UDoc *d = udoc_new();
    udoc_set_str(d, "v", "fresh");
    ucol_insert(col, d);
    udoc_free(d);
    JC(col->docs[col->count - 1]->_id == 45, "auto id follows 44");

    /* preserve_id=0 regenerates every id */
    UCollection *col2 = utinydb_collection(db, "t2");
    n = ucol_from_jsonl(col2, path, UTINYDB_IMPORT_MERGE, 0);
    JC(n == 3, "3 rows (no preserve)");
    JC(ucol_get(col2, 42) == NULL, "given id ignored");
    JC(col2->docs[0]->_id == 1 && col2->docs[2]->_id == 3,
       "auto ids 1..3");

    remove(path);
    utinydb_close(db);
}

static void test_import_from(void)
{
    printf("test_import_from\n");

    /* build the incoming file with two tables */
    UTinyDB *src = utinydb_memory();
    UCollection *users = utinydb_collection(src, "users");
    UDoc *u1 = udoc_new();
    udoc_set_int(u1, "age", 30);
    udoc_set_str(u1, "name", "new-alice");
    ucol_insert(users, u1);
    udoc_free(u1);
    UDoc *u2 = udoc_new();
    udoc_set_int(u2, "age", 40);
    ucol_insert(users, u2);
    udoc_free(u2);
    UCollection *logs = utinydb_collection(src, "logs");
    UDoc *lg = udoc_new();
    udoc_set_str(lg, "event", "open");
    ucol_insert(logs, lg);
    udoc_free(lg);
    const char *path = "tmp_import_from.json";
    JC(utinydb_save_as(src, path) == 1, "save source db");
    utinydb_close(src);

    /* --- merge: existing id 1 kept, id 2 added, new table created,
     *     unrelated local table untouched --- */
    UTinyDB *db = utinydb_memory();
    UCollection *local = utinydb_collection(db, "keepme");
    UCollection *users2 = utinydb_collection(db, "users");
    UDoc *old = udoc_new();
    udoc_set_int(old, "age", 1);   /* _id 1, must survive merge */
    ucol_insert(users2, old);
    udoc_free(old);
    UDoc *extra = udoc_new();
    udoc_set_str(extra, "k", "v");
    ucol_insert(local, extra);
    udoc_free(extra);

    int rc = utinydb_import_from(db, path, UTINYDB_IMPORT_MERGE);
    JC(rc == 0, "import merge");
    JC(users2->count == 2, "merge added missing row");
    JC(udoc_get_int(ucol_get(users2, 1), "age") == 1,
       "merge keeps existing");
    JC(udoc_get_int(ucol_get(users2, 2), "age") == 40,
       "merge inserts new");
    JC(local->count == 1, "unrelated table untouched");
    UCollection *logs2 = utinydb_collection(db, "logs");
    JC(logs2->count == 1, "new table created");

    /* --- upsert: id 1 updated in place --- */
    rc = utinydb_import_from(db, path, UTINYDB_IMPORT_UPSERT);
    JC(rc == 0, "import upsert");
    JC(udoc_get_int(ucol_get(users2, 1), "age") == 30,
       "upsert updates existing");
    JC(users2->count == 2, "upsert does not duplicate");
    JC(local->count == 1, "keepme still untouched");

    /* --- replace: local tables are gone (drop invalidates every
     * collection pointer -> re-fetch through the public API) --- */
    rc = utinydb_import_from(db, path, UTINYDB_IMPORT_REPLACE);
    JC(rc == 0, "import replace");
    UCollection *keep2 = utinydb_collection(db, "keepme");
    users2 = utinydb_collection(db, "users");
    logs2 = utinydb_collection(db, "logs");
    JC(keep2->count == 0, "replace clears unrelated tables");
    JC(users2->count == 2 && logs2->count == 1,
       "replace loads exactly the source tables");
    JC(udoc_get_int(ucol_get(users2, 1), "age") == 30,
       "replace loaded fresh rows");

    /* --- errors --- */
    rc = utinydb_import_from(db, "tmp_import_missing.json",
                             UTINYDB_IMPORT_MERGE);
    JC(rc == -1 && utinydb_last_error(db) == UTINYDB_ERR_IO,
       "missing file -> IO error");
    rc = utinydb_import_from(db, path, (UtImportMode)42);
    JC(rc == -1 && utinydb_last_error(db) == UTINYDB_ERR_INVALID,
       "invalid mode -> INVALID");

    const char *bad = "tmp_import_bad.json";
    write_text(bad, "{ not json");
    rc = utinydb_import_from(db, bad, UTINYDB_IMPORT_MERGE);
    JC(rc == -1 && utinydb_last_error(db) == UTINYDB_ERR_JSON,
       "bad file -> JSON error");
    remove(bad);

    remove(path);
    utinydb_close(db);
}
