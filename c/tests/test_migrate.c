/* Migrations (python tests/test_migration_format.py — TestMigrations
 * + version persistence). The file-format / _id policy tests of that
 * file live in test_errors.c / test_persistence.c / test_jsonl.c. */
#include "utinydb.h"
#include "utinydb_internal.h"

#include <stdio.h>
#include <string.h>

#define MGCK(cond)                                                    \
    do {                                                              \
        if (!(cond)) {                                                \
            utest_current_failed = 1;                                 \
            printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__,          \
                   #cond);                                            \
        }                                                             \
    } while (0)

/* one-shot: add migrated=1 to every doc of every collection */
static int mig_add_flag(UTinyDB *db, void *ud)
{
    (void)ud;
    for (size_t c = 0; c < db->col_count; c++) {
        UCollection *col = db->collections[c];
        for (size_t d = 0; d < col->count; d++) {
            udoc_set_int(col->docs[d], "migrated", 1);
        }
    }
    return 0;
}

/* chain step 1->2 : step=2 ; 2->3 : step=3 */
static int mig_step2(UTinyDB *db, void *ud)
{
    (void)ud;
    for (size_t c = 0; c < db->col_count; c++) {
        UCollection *col = db->collections[c];
        for (size_t d = 0; d < col->count; d++) {
            udoc_set_int(col->docs[d], "step", 2);
        }
    }
    return 0;
}

static int mig_step3(UTinyDB *db, void *ud)
{
    (void)ud;
    for (size_t c = 0; c < db->col_count; c++) {
        UCollection *col = db->collections[c];
        for (size_t d = 0; d < col->count; d++) {
            udoc_set_int(col->docs[d], "step", 3);
        }
    }
    return 0;
}

static int mig_noop(UTinyDB *db, void *ud)
{
    (void)db;
    (void)ud;
    return 0;
}

static void test_mig_version_property(void)
{
    utinydb_clear_migrations();
    UTinyDB *db = utinydb_memory();
    MGCK(utinydb_format_version(db) == 1);
    MGCK(UTINYDB_FORMAT_VERSION == 1);
    utinydb_close(db);
}

static void test_mig_one_shot(void)
{
    utinydb_clear_migrations();
    UTinyDB *db = utinydb_memory();
    UCollection *users = utinydb_collection(db, "users");
    UDoc *a = udoc_new();
    udoc_set_str(a, "name", "A");
    ucol_insert(users, a);
    udoc_free(a);

    MGCK(utinydb_migrate(db, 2, mig_add_flag, NULL) == 2);
    MGCK(utinydb_format_version(db) == 2);
    UCollection *u2 = utinydb_get_collection(db, "users");
    MGCK(u2 && u2->count == 1);
    if (u2 && u2->count == 1) {
        MGCK(udoc_get_int(u2->docs[0], "migrated") == 1);
    }
    utinydb_close(db);
}

static void test_mig_registered_chain(void)
{
    utinydb_clear_migrations();
    UTinyDB *db = utinydb_memory();
    UCollection *users = utinydb_collection(db, "users");
    UDoc *a = udoc_new();
    udoc_set_str(a, "name", "A");
    ucol_insert(users, a);
    udoc_free(a);

    MGCK(utinydb_register_migration(1, 2, mig_step2, NULL) == 0);
    MGCK(utinydb_register_migration(2, 3, mig_step3, NULL) == 0);
    MGCK(utinydb_migrate(db, 3, NULL, NULL) == 3);
    MGCK(utinydb_format_version(db) == 3);
    UCollection *u2 = utinydb_get_collection(db, "users");
    MGCK(u2 && u2->count == 1);
    if (u2 && u2->count == 1) {
        MGCK(udoc_get_int(u2->docs[0], "step") == 3);
    }
    utinydb_clear_migrations();          /* test isolation */
    utinydb_close(db);
}

static void test_mig_downwards_rejected(void)
{
    utinydb_clear_migrations();
    UTinyDB *db = utinydb_memory();
    MGCK(utinydb_migrate(db, 0, mig_noop, NULL) == -1);
    MGCK(utinydb_last_error(db) == UTINYDB_ERR_VERSION);
    MGCK(utinydb_format_version(db) == 1);      /* unchanged */
    utinydb_close(db);
}

static void test_mig_missing_link(void)
{
    utinydb_clear_migrations();
    UTinyDB *db = utinydb_memory();
    MGCK(utinydb_migrate(db, 5, NULL, NULL) == -1);
    MGCK(utinydb_last_error(db) == UTINYDB_ERR_VERSION);
    MGCK(utinydb_format_version(db) == 1);
    utinydb_close(db);
}

static void test_mig_auto_on_open(void)
{
    utinydb_clear_migrations();
    const char *path = "/tmp/utinydb_test_mig_auto.json";
    uio_remove_file(path);

    UTinyDB *db = utinydb_open(path);
    MGCK(db != NULL);
    if (db) {
        UCollection *users = utinydb_collection(db, "users");
        UDoc *a = udoc_new();
        udoc_set_str(a, "name", "A");
        ucol_insert(users, a);
        udoc_free(a);
        MGCK(utinydb_save(db) == 1);
        utinydb_close(db);
    }

    MGCK(utinydb_register_migration(1, 2, mig_add_flag, NULL) == 0);
    UTinyDBOptions opts;
    utinydb_options_default(&opts);
    opts.auto_migrate = 1;
    UTinyDB *db2 = utinydb_open_full(path, &opts);
    MGCK(db2 != NULL);
    if (db2) {
        MGCK(utinydb_format_version(db2) == 2);
        UCollection *u2 = utinydb_get_collection(db2, "users");
        MGCK(u2 && u2->count == 1);
        if (u2 && u2->count == 1) {
            MGCK(udoc_get_int(u2->docs[0], "migrated") == 1);
        }
        utinydb_close(db2);
    }
    utinydb_clear_migrations();
    uio_remove_file(path);
}

static void test_mig_persists_version(void)
{
    utinydb_clear_migrations();
    const char *path = "/tmp/utinydb_test_mig_persist.json";
    uio_remove_file(path);

    UTinyDB *db = utinydb_open(path);
    MGCK(db != NULL);
    if (db) {
        UCollection *users = utinydb_collection(db, "users");
        UDoc *a = udoc_new();
        udoc_set_str(a, "name", "A");
        ucol_insert(users, a);
        udoc_free(a);
        MGCK(utinydb_migrate(db, 2, mig_noop, NULL) == 2);
        utinydb_close(db);               /* dirty -> saves version 2 */
    }

    char *json = uio_read(path);
    MGCK(json != NULL);
    if (json) {
        MGCK(strstr(json, "\"version\": 2") != NULL);
        free(json);                      /* uio buffer: libc free */
    }
    uio_remove_file(path);
}
