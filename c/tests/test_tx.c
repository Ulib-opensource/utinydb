/* Transactions (python tests/test_transactions_extended.py port).
 *
 * Semantics under test: nested join, exception rollback, write-failure
 * rollback (read-only database = the failing-save seam), double
 * commit/rollback rejection, commit persistence, rollback leaving the
 * file untouched. The python thread test is covered by
 * test_threaded.c (operations serialized by the database lock). */
#include "utinydb.h"

#include <stdio.h>
#include <string.h>

#define TXCK(cond)                                                   \
    do {                                                             \
        if (!(cond)) {                                               \
            utest_current_failed = 1;                                \
            printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__,         \
                   #cond);                                           \
        }                                                            \
    } while (0)

/* memory db with users/Alice (python fixture) */
static UTinyDB *tx_seed(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *users = utinydb_collection(db, "users");
    UDoc *a = udoc_new();
    udoc_set_str(a, "name", "Alice");
    udoc_set_int(a, "age", 25);
    ucol_insert(users, a);
    udoc_free(a);
    return db;
}

static int tx_count_named(UTinyDB *db, const char *name)
{
    UCollection *col = utinydb_get_collection(db, "users");
    if (!col) return 0;
    UDoc *cond = udoc_new();
    udoc_set_str(cond, "name", name);
    UVec *r = ucol_find(col, cond);
    int n = (int)uvec_size(r);
    uvec_free(r);
    udoc_free(cond);
    return n;
}

static void test_tx_nested_shares_outer_commit(void)
{
    UTinyDB *db = tx_seed();
    UTinyDBTx *outer = utinydb_begin(db);
    TXCK(outer != NULL);
    UTinyDBTx *inner = utinydb_begin(db);
    TXCK(inner != NULL);
    TXCK(utinydb_tx_is_nested(inner));
    UCollection *in = utinydb_tx_collection(inner, "users");
    TXCK(in != NULL);
    UDoc *d = udoc_new();
    udoc_set_str(d, "name", "Inner");
    TXCK(ucol_insert(in, d) != NULL);
    udoc_free(d);
    utinydb_tx_free(inner);            /* nested: no-op join */
    TXCK(utinydb_tx_commit(outer) == 0);
    utinydb_tx_free(outer);
    TXCK(ucol_count(utinydb_get_collection(db, "users")) == 2);
    utinydb_close(db);
}

static void test_tx_nested_rollback_discards_everything(void)
{
    UTinyDB *db = tx_seed();
    UTinyDBTx *outer = utinydb_begin(db);
    TXCK(outer != NULL);
    UCollection *ou = utinydb_tx_collection(outer, "users");
    UDoc *d1 = udoc_new();
    udoc_set_str(d1, "name", "Outer");
    TXCK(ucol_insert(ou, d1) != NULL);
    udoc_free(d1);

    UTinyDBTx *inner = utinydb_begin(db);
    TXCK(inner != NULL && utinydb_tx_is_nested(inner));
    UCollection *in = utinydb_tx_collection(inner, "users");
    UDoc *d2 = udoc_new();
    udoc_set_str(d2, "name", "Inner");
    TXCK(ucol_insert(in, d2) != NULL);
    udoc_free(d2);

    /* simulated exception: inner rollback is a join no-op, the
     * OUTER rollback discards everything (python __exit__) */
    TXCK(utinydb_tx_rollback(inner) == 0);
    utinydb_tx_free(inner);
    TXCK(utinydb_tx_rollback(outer) == 0);
    utinydb_tx_free(outer);

    TXCK(ucol_count(utinydb_get_collection(db, "users")) == 1);
    utinydb_close(db);
}

static void test_tx_nested_handle_writes_to_outer(void)
{
    UTinyDB *db = tx_seed();
    UTinyDBTx *outer = utinydb_begin(db);
    TXCK(outer != NULL);
    {
        UTinyDBTx *inner = utinydb_begin(db);
        TXCK(inner != NULL);
        UCollection *in = utinydb_tx_collection(inner, "users");
        UDoc *d = udoc_new();
        udoc_set_str(d, "name", "Via nested handle");
        TXCK(ucol_insert(in, d) != NULL);
        udoc_free(d);
        utinydb_tx_free(inner);
    }
    TXCK(utinydb_tx_commit(outer) == 0);
    utinydb_tx_free(outer);
    TXCK(tx_count_named(db, "Via nested handle") == 1);
    utinydb_close(db);
}

static void test_tx_commit_failure_restores_state(void)
{
    const char *path = "/tmp/utinydb_test_tx_fail.json";
    uio_remove_file(path);

    /* seed the file */
    UTinyDB *db = utinydb_open(path);
    TXCK(db != NULL);
    if (db) {
        UCollection *users = utinydb_collection(db, "users");
        UDoc *a = udoc_new();
        udoc_set_str(a, "name", "Alice");
        ucol_insert(users, a);
        udoc_free(a);
        TXCK(utinydb_save(db) == 1);
        utinydb_close(db);
    }

    /* reopen READ-ONLY: the commit's save is the failing write */
    UTinyDBOptions opts;
    utinydb_options_default(&opts);
    opts.read_only = 1;
    db = utinydb_open_full(path, &opts);
    TXCK(db != NULL);
    if (db) {
        UTinyDBTx *tx = utinydb_begin(db);
        TXCK(tx != NULL);
        UCollection *users = utinydb_tx_collection(tx, "users");
        UDoc *c = udoc_new();
        udoc_set_str(c, "name", "Charlie");
        TXCK(ucol_insert(users, c) != NULL);
        udoc_free(c);

        TXCK(utinydb_tx_commit(tx) == -1);
        TXCK(utinydb_last_error(db) == UTINYDB_ERR_TRANSACTION);
        utinydb_tx_free(tx);

        /* state restored to pre-transaction */
        UCollection *main_users = utinydb_get_collection(db, "users");
        TXCK(main_users != NULL);
        TXCK(ucol_count(main_users) == 1);
        TXCK(tx_count_named(db, "Alice") == 1);
        TXCK(tx_count_named(db, "Charlie") == 0);
        TXCK(db->tx_depth == 0);
        utinydb_close(db);
    }
    uio_remove_file(path);
}

static void test_tx_double_commit_rejected(void)
{
    UTinyDB *db = tx_seed();
    UTinyDBTx *tx = utinydb_begin(db);
    TXCK(tx != NULL);
    UCollection *users = utinydb_tx_collection(tx, "users");
    UDoc *d = udoc_new();
    udoc_set_str(d, "name", "X");
    TXCK(ucol_insert(users, d) != NULL);
    udoc_free(d);
    TXCK(utinydb_tx_commit(tx) == 0);
    TXCK(utinydb_tx_commit(tx) == -1);
    TXCK(utinydb_last_error(db) == UTINYDB_ERR_TRANSACTION);
    utinydb_tx_free(tx);
    utinydb_close(db);
}

static void test_tx_commit_after_rollback_rejected(void)
{
    UTinyDB *db = tx_seed();
    UTinyDBTx *tx = utinydb_begin(db);
    TXCK(tx != NULL);
    UCollection *users = utinydb_tx_collection(tx, "users");
    UDoc *d = udoc_new();
    udoc_set_str(d, "name", "X");
    TXCK(ucol_insert(users, d) != NULL);
    udoc_free(d);
    TXCK(utinydb_tx_rollback(tx) == 0);
    TXCK(utinydb_tx_commit(tx) == -1);
    TXCK(utinydb_last_error(db) == UTINYDB_ERR_TRANSACTION);
    utinydb_tx_free(tx);
    utinydb_close(db);
}

static void test_tx_commit_is_saved(void)
{
    const char *path = "/tmp/utinydb_test_tx_save.json";
    uio_remove_file(path);

    UTinyDB *db = utinydb_open(path);
    TXCK(db != NULL);
    if (db) {
        UCollection *users = utinydb_collection(db, "users");
        UDoc *a = udoc_new();
        udoc_set_str(a, "name", "Alice");
        ucol_insert(users, a);
        udoc_free(a);

        UTinyDBTx *tx = utinydb_begin(db);
        TXCK(tx != NULL);
        UCollection *tu = utinydb_tx_collection(tx, "users");
        UDoc *c = udoc_new();
        udoc_set_str(c, "name", "Committed");
        TXCK(ucol_insert(tu, c) != NULL);
        udoc_free(c);
        TXCK(utinydb_tx_commit(tx) == 0);
        utinydb_tx_free(tx);
        utinydb_close(db);
    }

    UTinyDB *db2 = utinydb_open(path);
    TXCK(db2 != NULL);
    if (db2) {
        TXCK(tx_count_named(db2, "Committed") == 1);
        utinydb_close(db2);
    }
    uio_remove_file(path);
}

static void test_tx_rollback_keeps_file_unchanged(void)
{
    const char *path = "/tmp/utinydb_test_tx_rollback.json";
    uio_remove_file(path);

    UTinyDB *db = utinydb_open(path);
    TXCK(db != NULL);
    if (db) {
        UCollection *users = utinydb_collection(db, "users");
        UDoc *a = udoc_new();
        udoc_set_str(a, "name", "Alice");
        ucol_insert(users, a);
        udoc_free(a);

        UTinyDBTx *tx = utinydb_begin(db);
        TXCK(tx != NULL);
        UCollection *tu = utinydb_tx_collection(tx, "users");
        UDoc *g = udoc_new();
        udoc_set_str(g, "name", "Ghost");
        TXCK(ucol_insert(tu, g) != NULL);
        udoc_free(g);
        TXCK(utinydb_tx_rollback(tx) == 0);
        utinydb_tx_free(tx);
        utinydb_close(db);
    }

    UTinyDB *db2 = utinydb_open(path);
    TXCK(db2 != NULL);
    if (db2) {
        TXCK(tx_count_named(db2, "Ghost") == 0);
        TXCK(tx_count_named(db2, "Alice") == 1);
        utinydb_close(db2);
    }
    uio_remove_file(path);
}
