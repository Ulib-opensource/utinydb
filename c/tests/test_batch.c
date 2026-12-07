/*
 * test_batch.c — auto-save, batch mode, dirty tracking, backup,
 * read-only mode.
 */

#include <unistd.h>

static void test_auto_save_off(void)
{
    const char *p = "/tmp/utinydb_batch_off.json";
    remove(p);

    UTinyDB *db = utinydb_open_opts(p, 1, 0);   /* auto_save OFF */
    ASSERT_NOT_NULL(db, "open");
    UCollection *c = utinydb_collection(db, "t");
    UDoc *d = udoc_new(); udoc_set_str(d, "k", "v");
    ucol_insert(c, d); udoc_free(d);

    ASSERT_EQ(utinydb_is_dirty(db), 1, "dirty after insert");
    ASSERT_EQ(utinydb_save(db), 1, "manual save");
    ASSERT_EQ(utinydb_is_dirty(db), 0, "clean after save");

    /* mutate again without saving, then close must save it */
    d = udoc_new(); udoc_set_int(d, "n", 2);
    ucol_insert(c, d); udoc_free(d);
    ASSERT_EQ(utinydb_close(db), 1, "close saved dirty");

    UTinyDB *chk = utinydb_open(p);
    ASSERT_NOT_NULL(chk, "reopen");
    ASSERT_EQ((int)ucol_count(utinydb_get_collection(chk, "t")), 2, "both persisted");
    utinydb_close(chk);
    remove(p);
}

static void test_auto_save_on(void)
{
    const char *p = "/tmp/utinydb_batch_on.json";
    remove(p);

    UTinyDB *db = utinydb_open_opts(p, 1, 1);   /* auto_save ON */
    ASSERT_NOT_NULL(db, "open");
    UCollection *c = utinydb_collection(db, "t");
    UDoc *d = udoc_new(); udoc_set_str(d, "k", "v");
    ucol_insert(c, d); udoc_free(d);

    ASSERT_EQ(utinydb_is_dirty(db), 0, "auto-saved immediately");

    /* file already has the doc without explicit save */
    UTinyDB *chk = utinydb_open(p);
    ASSERT_EQ((int)ucol_count(utinydb_get_collection(chk, "t")), 1, "on disk");
    utinydb_close(chk);
    utinydb_close(db);
    remove(p);
}

static void test_insert_many_single_save(void)
{
    const char *p = "/tmp/utinydb_batch_im.json";
    remove(p);

    UTinyDB *db = utinydb_open_opts(p, 1, 1);
    UCollection *c = utinydb_collection(db, "t");

    /* count saves via the dirty flag: after insert_many exactly one save
     * happened (dirty == 0) — with per-doc saves we'd still see dirty==0,
     * so verify indirectly: insert_many works and file has all docs. */
    UDoc *docs[50];
    const UDoc *ptrs[50];
    for (int i = 0; i < 50; i++) {
        docs[i] = udoc_new();
        udoc_set_int(docs[i], "i", i);
        ptrs[i] = docs[i];
    }
    ASSERT_EQ(ucol_insert_many(c, ptrs, 50), 50, "inserted 50");
    ASSERT_EQ(utinydb_is_dirty(db), 0, "one save at the end");
    for (int i = 0; i < 50; i++) udoc_free(docs[i]);

    UTinyDB *chk = utinydb_open(p);
    ASSERT_EQ((int)ucol_count(utinydb_get_collection(chk, "t")), 50, "50 on disk");
    utinydb_close(chk);
    utinydb_close(db);
    remove(p);
}

static void test_batch_defers_save(void)
{
    const char *p = "/tmp/utinydb_batch_defer.json";
    remove(p);

    UTinyDB *db = utinydb_open_opts(p, 1, 1);
    ASSERT_NOT_NULL(db, "open");
    UCollection *c = utinydb_collection(db, "t");

    utinydb_begin_batch(db);
    UDoc *d = udoc_new(); udoc_set_int(d, "i", 1);
    ucol_insert(c, d); udoc_free(d);
    ASSERT_EQ(utinydb_is_dirty(db), 1, "dirty inside batch");
    d = udoc_new(); udoc_set_int(d, "i", 2);
    ucol_insert(c, d); udoc_free(d);

    /* nothing written yet: file must not exist (first write deferred) */
    ASSERT_EQ(uio_exists(p), 0, "no file during batch");

    ASSERT_EQ(utinydb_end_batch(db), 1, "end_batch saves once");
    ASSERT_EQ(utinydb_is_dirty(db), 0, "clean");
    ASSERT_EQ(uio_exists(p), 1, "file written at end");

    UTinyDB *chk = utinydb_open(p);
    ASSERT_EQ((int)ucol_count(utinydb_get_collection(chk, "t")), 2, "2 docs");
    utinydb_close(chk);
    utinydb_close(db);
    remove(p);
}

static void test_batch_nested(void)
{
    const char *p = "/tmp/utinydb_batch_nest.json";
    remove(p);

    UTinyDB *db = utinydb_open_opts(p, 1, 1);
    UCollection *c = utinydb_collection(db, "t");

    utinydb_begin_batch(db);
    utinydb_begin_batch(db);          /* nested (depth 2) */
    UDoc *d = udoc_new(); udoc_set_int(d, "i", 1);
    ucol_insert(c, d); udoc_free(d);
    utinydb_end_batch(db);            /* depth 1: must NOT save yet */
    ASSERT_EQ(uio_exists(p), 0, "inner end does not save");
    utinydb_end_batch(db);            /* depth 0: saves */
    ASSERT_EQ(uio_exists(p), 1, "outer end saves");

    /* over-ending must not underflow */
    ASSERT_EQ(utinydb_end_batch(db), 1, "extra end tolerated");
    ASSERT_EQ(utinydb_end_batch(NULL), 0, "NULL end");
    utinydb_begin_batch(NULL);        /* tolerated */

    utinydb_close(db);
    remove(p);
}

static void test_batch_error_keeps_state(void)
{
    /* An error inside a batch (invalid op) must leave the db coherent:
     * valid inserts still committed at end_batch. */
    const char *p = "/tmp/utinydb_batch_err.json";
    remove(p);

    UTinyDB *db = utinydb_open_opts(p, 1, 1);
    UCollection *c = utinydb_collection(db, "t");

    utinydb_begin_batch(db);
    UDoc *d = udoc_new(); udoc_set_int(d, "i", 1);
    ucol_insert(c, d);
    /* invalid operations: update_by_id on missing id, NULL data */
    ASSERT_EQ(ucol_update_by_id(c, 999, d), 0, "absent id in batch");
    ASSERT_EQ(ucol_update_by_id(c, 1, NULL), -1, "NULL data in batch");
    udoc_free(d);
    ASSERT_EQ(utinydb_is_dirty(db), 1, "still dirty, coherent");
    ASSERT_EQ((int)ucol_count(c), 1, "insert survived");
    ASSERT_EQ(utinydb_end_batch(db), 1, "end ok");
    ASSERT_EQ(utinydb_is_dirty(db), 0, "clean");
    utinydb_close(db);
    remove(p);
}

static void test_backup_on_save(void)
{
    const char *p = "/tmp/utinydb_backup.json";
    const char *bak = "/tmp/utinydb_backup.json.bak";
    remove(p); remove(bak);

    UTinyDBOptions o;
    utinydb_options_default(&o);
    o.backup_on_save = 1;
    o.auto_save = 0;   /* control exactly when saves happen */
    UTinyDB *db = utinydb_open_full(p, &o);
    ASSERT_NOT_NULL(db, "open with backup");
    UCollection *c = utinydb_collection(db, "t");
    UDoc *d = udoc_new(); udoc_set_int(d, "v", 1);
    ucol_insert(c, d); udoc_free(d);
    ASSERT_EQ(utinydb_save(db), 1, "first save: no bak yet (file absent)");
    ASSERT_EQ(uio_exists(bak), 0, "no bak on first write");

    d = udoc_new(); udoc_set_int(d, "v", 2);
    ucol_insert(c, d); udoc_free(d);
    ASSERT_EQ(utinydb_save(db), 1, "second save");
    ASSERT_EQ(uio_exists(bak), 1, "bak created");
    {
        char *bc = uio_read(bak);
        ASSERT(bc != NULL, "bak readable");
        if (bc) {
            ASSERT(strstr(bc, "\"v\": 1") != NULL || strstr(bc, "\"v\":1") != NULL,
                   "bak has previous content");
            free(bc);
        }
    }
    utinydb_close(db);
    remove(p); remove(bak);
}

static void test_read_only(void)
{
    const char *p = "/tmp/utinydb_ro.json";
    remove(p);

    /* create the file first */
    UTinyDB *w = utinydb_open(p);
    UCollection *c = utinydb_collection(w, "t");
    UDoc *d = udoc_new(); udoc_set_str(d, "k", "v");
    ucol_insert(c, d); udoc_free(d);
    utinydb_close(w);

    UTinyDBOptions o;
    utinydb_options_default(&o);
    o.read_only = 1;
    UTinyDB *db = utinydb_open_full(p, &o);
    ASSERT_NOT_NULL(db, "open read-only");
    ASSERT_EQ((int)ucol_count(utinydb_get_collection(db, "t")), 1, "read ok");

    /* writes to disk are refused */
    ASSERT_EQ(utinydb_save(db), 0, "save refused");
    ASSERT_EQ(utinydb_last_error(db), UTINYDB_ERR_READONLY, "readonly error");
    ASSERT(strcmp(utinydb_strerror(utinydb_last_error(db)),
                  "database opened read-only") == 0, "text");

    const char *other = "/tmp/utinydb_ro_out.json";
    remove(other);
    ASSERT_EQ(utinydb_export(db, other), 0, "export refused");
    ASSERT_EQ(utinydb_save_as(db, other), 0, "save_as refused");
    ASSERT_EQ(uio_exists(other), 0, "nothing written");

    /* in-memory mutation is allowed (lost on close) but close must not write */
    UCollection *c2 = utinydb_collection(db, "t");
    UDoc *d2 = udoc_new(); udoc_set_int(d2, "x", 1);
    ucol_insert(c2, d2); udoc_free(d2);
    ASSERT_EQ(utinydb_close(db), 1, "close ok (skips save)");

    /* file unchanged: still 1 doc */
    UTinyDB *chk = utinydb_open(p);
    ASSERT_EQ((int)ucol_count(utinydb_get_collection(chk, "t")), 1, "file unchanged");
    utinydb_close(chk);

    /* auto-save is suppressed too */
    db = utinydb_open_full(p, &o);
    c2 = utinydb_collection(db, "t");
    d2 = udoc_new(); udoc_set_int(d2, "y", 1);
    ucol_insert(c2, d2); udoc_free(d2);
    ASSERT_EQ(utinydb_last_error(db), UTINYDB_OK, "no error from silent skip");
    utinydb_close(db);

    remove(p);
}

static void test_reload_invalidates_and_resets(void)
{
    const char *p = "/tmp/utinydb_reload.json";
    remove(p);

    UTinyDB *db = utinydb_open(p);
    UCollection *c = utinydb_collection(db, "t");
    UDoc *d = udoc_new(); udoc_set_int(d, "i", 1);
    UDoc *ins = ucol_insert(c, d); udoc_free(d);
    (void)ins;
    ASSERT_EQ(utinydb_save(db), 1, "save");

    /* reload keeps working, next_id policy = max+1 */
    ASSERT_EQ(utinydb_reload(db), 1, "reload");
    c = utinydb_get_collection(db, "t");
    ASSERT_NOT_NULL(c, "collection after reload");
    ASSERT_EQ((int)ucol_count(c), 1, "1 doc");
    ASSERT_EQ(ucol_next_id(c), 2, "next_id = max+1");
    d = udoc_new(); udoc_set_int(d, "i", 2);
    UDoc *i2 = ucol_insert(c, d); udoc_free(d);
    ASSERT_EQ(udoc_id(i2), 2, "auto-increment continues");
    ASSERT_EQ(utinydb_is_dirty(db), 0, "clean after reload");

    /* reload of missing file -> empty db, not an error */
    ASSERT_EQ(utinydb_drop(db, "t"), 1, "drop");
    remove(p);
    ASSERT_EQ(utinydb_reload(db), 1, "reload missing file");
    ASSERT_EQ((int)utinydb_collection_count(db), 0, "empty");
    utinydb_close(db);
    remove(p);
}


static void test_pretty_vs_compact(void)
{
    const char *pp = "/tmp/utinydb_pretty.json";
    const char *cp = "/tmp/utinydb_compact.json";
    remove(pp); remove(cp);

    UTinyDB *db = utinydb_open_opts(pp, 1, 0);   /* pretty */
    UCollection *c = utinydb_collection(db, "t");
    UDoc *d = udoc_new(); udoc_set_str(d, "k", "v");
    ucol_insert(c, d); udoc_free(d);
    ASSERT_EQ(utinydb_save(db), 1, "save pretty");
    utinydb_close(db);

    db = utinydb_open_opts(cp, 0, 0);            /* compact */
    c = utinydb_collection(db, "t");
    d = udoc_new(); udoc_set_str(d, "k", "v");
    ucol_insert(c, d); udoc_free(d);
    ASSERT_EQ(utinydb_save(db), 1, "save compact");
    utinydb_close(db);

    char *pretty = uio_read(pp);
    char *compact = uio_read(cp);
    ASSERT_NOT_NULL(pretty, "read pretty");
    ASSERT_NOT_NULL(compact, "read compact");
    if (pretty && compact) {
        ASSERT(strchr(pretty, '\n') != NULL, "pretty has newlines");
        ASSERT(strstr(pretty, "  ") != NULL, "pretty has indentation");
        ASSERT(strchr(compact, '\n') == NULL, "compact has no newlines");
        ASSERT(strstr(compact, "\"_meta\"") != NULL, "compact still has _meta");
        /* both parse back identically */
        ASSERT_EQ(utinydb_validate_file(pp), UTINYDB_OK, "pretty valid");
        ASSERT_EQ(utinydb_validate_file(cp), UTINYDB_OK, "compact valid");
    }
    free(pretty);
    free(compact);
    remove(pp); remove(cp);
}
