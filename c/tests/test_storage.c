/* Storage observability + file lock (python
 * tests/test_storage_backends.py — TestPluggableStorage (memory /
 * pretty), TestFileLock, TestExternalModification). The codec,
 * caching-middleware and custom-backend tests live with their own
 * feature commits; atomic-write + corrupt-file policy are already
 * covered by test_persistence / test_errors. */
#include "utinydb.h"

#include <stdio.h>
#include <string.h>

#define STCK(cond)                                                    \
    do {                                                              \
        if (!(cond)) {                                                \
            utest_current_failed = 1;                                 \
            printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__,          \
                   #cond);                                            \
        }                                                             \
    } while (0)

static void test_st_memory_size(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *users = utinydb_collection(db, "users");
    UDoc *a = udoc_new();
    udoc_set_str(a, "name", "Alice");
    ucol_insert(users, a);
    udoc_free(a);
    STCK(utinydb_size(db) == 0);          /* no backing file */
    utinydb_close(db);
}

static void test_st_json_pretty_off(void)
{
    const char *path = "/tmp/utinydb_test_st_min.json";
    uio_remove_file(path);

    UTinyDBOptions opts;
    utinydb_options_default(&opts);
    opts.pretty = 0;
    UTinyDB *db = utinydb_open_full(path, &opts);
    STCK(db != NULL);
    if (db) {
        UCollection *users = utinydb_collection(db, "users");
        UDoc *a = udoc_new();
        udoc_set_str(a, "name", "Alice");
        ucol_insert(users, a);
        udoc_free(a);
        STCK(utinydb_save(db) == 1);
        utinydb_close(db);
    }
    char *raw = uio_read(path);
    STCK(raw != NULL);
    if (raw) {
        STCK(strchr(raw, '\n') == NULL);  /* minified */
        free(raw);                        /* uio buffer: libc free */
    }
    uio_remove_file(path);
}

static void test_st_file_lock_exclusive(void)
{
    const char *path = "/tmp/utinydb_test_st_lock.json";
    uio_remove_file(path);
    uio_remove_file("/tmp/utinydb_test_st_lock.json.lock");

    UTinyDBOptions opts;
    utinydb_options_default(&opts);
    opts.file_lock = 1;
    UTinyDB *a = utinydb_open_full(path, &opts);
    STCK(a != NULL);

    /* second exclusive opener must fail (python StorageError) */
    UTinyDB *b = utinydb_open_full(path, &opts);
    STCK(b == NULL);
    if (a) utinydb_close(a);

    /* released on close -> can open again */
    UTinyDB *c = utinydb_open_full(path, &opts);
    STCK(c != NULL);
    if (c) utinydb_close(c);
    uio_remove_file(path);
    uio_remove_file("/tmp/utinydb_test_st_lock.json.lock");
}

static void test_st_no_lock_by_default(void)
{
    const char *path = "/tmp/utinydb_test_st_nolock.json";
    uio_remove_file(path);

    UTinyDB *a = utinydb_open(path);
    STCK(a != NULL);
    UTinyDB *b = utinydb_open(path);      /* no error without file_lock */
    STCK(b != NULL);
    if (a) utinydb_close(a);
    if (b) utinydb_close(b);
    uio_remove_file(path);
}

static void test_st_lock_released_on_close(void)
{
    const char *path = "/tmp/utinydb_test_st_rel.json";
    uio_remove_file(path);
    uio_remove_file("/tmp/utinydb_test_st_rel.json.lock");

    UTinyDBOptions opts;
    utinydb_options_default(&opts);
    opts.file_lock = 1;
    UTinyDB *a = utinydb_open_full(path, &opts);
    STCK(a != NULL);
    if (a) {
        UCollection *t = utinydb_collection(a, "t");
        UDoc *d = udoc_new();
        udoc_set_int(d, "a", 1);
        ucol_insert(t, d);
        udoc_free(d);
        utinydb_close(a);                 /* releases the lock */
    }
    UTinyDB *c = utinydb_open_full(path, &opts);
    STCK(c != NULL);
    if (c) utinydb_close(c);
    uio_remove_file(path);
    uio_remove_file("/tmp/utinydb_test_st_rel.json.lock");
}

static void test_st_external_false_after_save(void)
{
    const char *path = "/tmp/utinydb_test_st_ext1.json";
    uio_remove_file(path);

    UTinyDB *db = utinydb_open(path);
    STCK(db != NULL);
    if (db) {
        UCollection *users = utinydb_collection(db, "users");
        UDoc *a = udoc_new();
        udoc_set_str(a, "name", "Alice");
        ucol_insert(users, a);            /* auto-save stamps */
        udoc_free(a);
        STCK(utinydb_changed_externally(db) == 0);
        utinydb_close(db);
    }
    uio_remove_file(path);
}

static void test_st_external_detects_and_reload(void)
{
    const char *path = "/tmp/utinydb_test_st_ext2.json";
    uio_remove_file(path);

    UTinyDB *db = utinydb_open(path);
    STCK(db != NULL);
    if (db) {
        UCollection *users = utinydb_collection(db, "users");
        UDoc *a = udoc_new();
        udoc_set_str(a, "name", "Alice");
        ucol_insert(users, a);
        udoc_free(a);
        STCK(utinydb_changed_externally(db) == 0);

        /* external edit: a SECOND writer appends a row (size and
         * mtime both change) */
        UTinyDB *ext = utinydb_open(path);
        STCK(ext != NULL);
        if (ext) {
            UCollection *eu = utinydb_collection(ext, "users");
            UDoc *m = udoc_new();
            udoc_set_str(m, "name", "Manual");
            ucol_insert(eu, m);
            udoc_free(m);
            utinydb_close(ext);
        }

        STCK(utinydb_changed_externally(db) == 1);
        STCK(utinydb_reload(db) == 1);
        STCK(ucol_count(utinydb_get_collection(db, "users")) == 2);
        STCK(utinydb_changed_externally(db) == 0);
        utinydb_close(db);
    }
    uio_remove_file(path);
}
