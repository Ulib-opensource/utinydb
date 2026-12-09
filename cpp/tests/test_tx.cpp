/* Transactions — port of python/tests/test_transactions_extended.py.
 *
 * Nested join, exception rollback, write-failure rollback (read-only
 * open = the failing-save seam), double commit/rollback rejection,
 * commit persistence, rollback leaving the file untouched. The python
 * thread test maps to the threaded suite (operations serialized by
 * the database lock). */
#include "utinydb.hpp"

#include <filesystem>
#include <string>

namespace fs = std::filesystem;

#define TXCHECK(cond) ASSERT((cond), #cond)

/* memory db with users/Alice (python fixture) */
static std::unique_ptr<utinydb::Database> tx_seed()
{
    auto db = utinydb::Database::memory();
    auto &users = db->collection("users");
    utinydb::Doc a;
    a.set_str("name", "Alice");
    a.set_int("age", 25);
    (void)users.insert(a);
    return db;
}

static int tx_count_named(utinydb::Database &db, const std::string &name)
{
    const utinydb::Collection *col = db.find_collection("users");
    if (!col) return 0;
    utinydb::Doc cond;
    cond.set_str("name", name);
    return static_cast<int>(col->find(cond).size());
}

static void test_tx_nested_shares_outer_commit()
{
    auto db = tx_seed();
    {
        auto outer = db->begin();
        {
            auto inner = db->begin();
            TXCHECK(inner.nested());
            utinydb::Doc d;
            d.set_str("name", "Inner");
            (void)inner["users"].insert(d);
        }                       /* inner dtor: join no-op */
        outer.commit();
    }
    TXCHECK(db->collection("users").count() == 2);   /* Alice + Inner */
}

static void test_tx_nested_rollback_discards_everything()
{
    auto db = tx_seed();
    try {
        auto outer = db->begin();
        utinydb::Doc d1;
        d1.set_str("name", "Outer");
        (void)outer["users"].insert(d1);
        {
            auto inner = db->begin();
            TXCHECK(inner.nested());
            utinydb::Doc d2;
            d2.set_str("name", "Inner");
            (void)inner["users"].insert(d2);
            /* simulated exception: leave the scope, then the outer
             * block raises — here both are explicit rollbacks */
            inner.rollback();        /* nested: no-op join */
        }
        outer.rollback();
    } catch (...) {
        TXCHECK(false);
    }
    TXCHECK(db->collection("users").count() == 1);   /* Alice */
}

static void test_tx_nested_handle_writes_to_outer()
{
    auto db = tx_seed();
    {
        auto outer = db->begin();
        {
            auto inner = db->begin();
            utinydb::Doc d;
            d.set_str("name", "Via nested handle");
            (void)inner["users"].insert(d);
        }
        outer.commit();
    }
    TXCHECK(tx_count_named(*db, "Via nested handle") == 1);
}

static void test_tx_commit_failure_restores_state()
{
    const std::string path = "/tmp/utinydb_test_tx_cpp_fail.json";
    fs::remove(path);

    /* seed the file */
    {
        auto db = utinydb::Database::open(path);
        TXCHECK(db != nullptr);
        auto &users = db->collection("users");
        utinydb::Doc a;
        a.set_str("name", "Alice");
        (void)users.insert(a);
        TXCHECK(db->save());
    }

    /* reopen READ-ONLY: the commit's save is the failing write */
    utinydb::OpenOptions opts;
    opts.read_only = true;
    auto db = utinydb::Database::open(path, opts);
    TXCHECK(db != nullptr);
    bool threw = false;
    try {
        auto tx = db->begin();
        utinydb::Doc c;
        c.set_str("name", "Charlie");
        (void)tx["users"].insert(c);
        tx.commit();
    } catch (const utinydb::TransactionError &) {
        threw = true;
    }
    TXCHECK(threw);
    TXCHECK(!db->in_transaction());
    /* state restored to pre-transaction */
    TXCHECK(tx_count_named(*db, "Alice") == 1);
    TXCHECK(tx_count_named(*db, "Charlie") == 0);
    TXCHECK(db->collection("users").count() == 1);
    fs::remove(path);
}

static void test_tx_double_commit_rejected()
{
    auto db = tx_seed();
    auto tx = db->begin();
    utinydb::Doc d;
    d.set_str("name", "X");
    (void)tx["users"].insert(d);
    tx.commit();
    bool threw = false;
    try {
        tx.commit();
    } catch (const utinydb::TransactionError &) {
        threw = true;
    }
    TXCHECK(threw);
}

static void test_tx_commit_after_rollback_rejected()
{
    auto db = tx_seed();
    auto tx = db->begin();
    utinydb::Doc d;
    d.set_str("name", "X");
    (void)tx["users"].insert(d);
    tx.rollback();
    bool threw = false;
    try {
        tx.commit();
    } catch (const utinydb::TransactionError &) {
        threw = true;
    }
    TXCHECK(threw);
}

static void test_tx_commit_is_saved()
{
    const std::string path = "/tmp/utinydb_test_tx_cpp_save.json";
    fs::remove(path);

    {
        auto db = utinydb::Database::open(path);
        TXCHECK(db != nullptr);
        auto &users = db->collection("users");
        utinydb::Doc a;
        a.set_str("name", "Alice");
        (void)users.insert(a);

        auto tx = db->begin();
        utinydb::Doc c;
        c.set_str("name", "Committed");
        (void)tx["users"].insert(c);
        tx.commit();
    }

    auto db2 = utinydb::Database::open(path);
    TXCHECK(db2 != nullptr);
    TXCHECK(tx_count_named(*db2, "Committed") == 1);
    fs::remove(path);
}

static void test_tx_rollback_keeps_file_unchanged()
{
    const std::string path = "/tmp/utinydb_test_tx_cpp_rollback.json";
    fs::remove(path);

    {
        auto db = utinydb::Database::open(path);
        TXCHECK(db != nullptr);
        auto &users = db->collection("users");
        utinydb::Doc a;
        a.set_str("name", "Alice");
        (void)users.insert(a);

        auto tx = db->begin();
        utinydb::Doc g;
        g.set_str("name", "Ghost");
        (void)tx["users"].insert(g);
        tx.rollback();
    }

    auto db2 = utinydb::Database::open(path);
    TXCHECK(db2 != nullptr);
    TXCHECK(tx_count_named(*db2, "Ghost") == 0);
    TXCHECK(tx_count_named(*db2, "Alice") == 1);
    fs::remove(path);
}
