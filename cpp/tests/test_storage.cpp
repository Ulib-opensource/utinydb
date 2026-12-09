// Storage observability + file lock (python tests/test_storage_backends.py:
// TestPluggableStorage memory/pretty, TestFileLock, TestExternalModification).
// Codec/caching/custom-backend tests follow with their feature commits;
// atomic-write + corrupt-file policy already live in test_persistence /
// test_errors. Tests do not access private members.
#include "utinydb.hpp"

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

#define STCK(cond) ASSERT((cond), #cond)

static std::string st_read_file(const std::string &p)
{
    std::ifstream f(p);
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

static void test_st_memory_size()
{
    auto db = utinydb::Database::memory();
    auto &users = db->collection("users");
    utinydb::Doc a;
    a.set_str("name", "Alice");
    users.insert(a);
    ASSERT_EQ(db->size(), 0LL, "no backing file");
}

static void test_st_json_pretty_off()
{
    const char *path = "/tmp/utinydb_test_st_min.json";
    std::remove(path);

    utinydb::OpenOptions opts;
    opts.pretty = false;
    auto db = utinydb::Database::open(path, opts);
    STCK(db != nullptr);
    if (db) {
        auto &users = db->collection("users");
        utinydb::Doc a;
        a.set_str("name", "Alice");
        users.insert(a);
        STCK(db->save());
    }
    std::string raw = st_read_file(path);
    STCK(!raw.empty());
    STCK(raw.find('\n') == std::string::npos);   /* minified */
    db.reset();
    std::remove(path);
}

static void test_st_file_lock_exclusive()
{
    const char *path = "/tmp/utinydb_test_st_lock.json";
    std::remove(path);
    std::remove("/tmp/utinydb_test_st_lock.json.lock");

    utinydb::OpenOptions opts;
    opts.file_lock = true;
    auto a = utinydb::Database::open(path, opts);
    STCK(a != nullptr);

    /* second exclusive opener must fail (python StorageError) */
    bool threw = false;
    try {
        auto b = utinydb::Database::open(path, opts);
        (void)b;
    } catch (const utinydb::StorageError &) {
        threw = true;
    }
    STCK(threw);

    a.reset();   /* releases the lock */
    auto c = utinydb::Database::open(path, opts);
    STCK(c != nullptr);
    c.reset();
    std::remove(path);
    std::remove("/tmp/utinydb_test_st_lock.json.lock");
}

static void test_st_no_lock_by_default()
{
    const char *path = "/tmp/utinydb_test_st_nolock.json";
    std::remove(path);

    auto a = utinydb::Database::open(path);
    STCK(a != nullptr);
    auto b = utinydb::Database::open(path);   /* no error without lock */
    STCK(b != nullptr);
    a.reset();
    b.reset();
    std::remove(path);
}

static void test_st_lock_released_on_close()
{
    const char *path = "/tmp/utinydb_test_st_rel.json";
    std::remove(path);
    std::remove("/tmp/utinydb_test_st_rel.json.lock");

    utinydb::OpenOptions opts;
    opts.file_lock = true;
    {
        auto a = utinydb::Database::open(path, opts);
        STCK(a != nullptr);
        if (a) {
            auto &t = a->collection("t");
            utinydb::Doc d;
            d.set_str("a", "1");
            t.insert(d);
        }
    }   /* dtor releases the lock */
    auto c = utinydb::Database::open(path, opts);
    STCK(c != nullptr);
    c.reset();
    std::remove(path);
    std::remove("/tmp/utinydb_test_st_rel.json.lock");
}

static void test_st_external_false_after_save()
{
    const char *path = "/tmp/utinydb_test_st_ext1.json";
    std::remove(path);

    auto db = utinydb::Database::open(path);
    STCK(db != nullptr);
    if (db) {
        auto &users = db->collection("users");
        utinydb::Doc a;
        a.set_str("name", "Alice");
        users.insert(a);                 /* auto-save stamps */
        STCK(!db->changed_externally());
    }
    db.reset();
    std::remove(path);
}

static void test_st_external_detects_and_reload()
{
    const char *path = "/tmp/utinydb_test_st_ext2.json";
    std::remove(path);

    auto db = utinydb::Database::open(path);
    STCK(db != nullptr);
    if (db) {
        auto &users = db->collection("users");
        utinydb::Doc a;
        a.set_str("name", "Alice");
        users.insert(a);
        STCK(!db->changed_externally());

        /* external edit: a SECOND writer appends a row */
        {
            auto ext = utinydb::Database::open(path);
            STCK(ext != nullptr);
            if (ext) {
                auto &eu = ext->collection("users");
                utinydb::Doc m;
                m.set_str("name", "Manual");
                eu.insert(m);
            }
        }

        STCK(db->changed_externally());
        STCK(db->reload());
        ASSERT_EQ(db->collection("users").count(), 2, "reloaded rows");
        STCK(!db->changed_externally());
    }
    db.reset();
    std::remove(path);
}
