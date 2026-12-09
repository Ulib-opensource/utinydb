/* Migrations — port of python/tests/test_migration_format.py
 * (TestMigrations + version persistence). The file-format / _id
 * policy tests of that file live in test_format / test_persistence. */
#include "utinydb.hpp"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace fs = std::filesystem;

#define MGCHECK(cond) ASSERT((cond), #cond)

/* one-shot: add migrated=1 to every doc of every collection */
static void mig_add_flag(utinydb::Database &db)
{
    for (int i = 0; i < db.collection_count(); i++) {
        for (utinydb::Doc *d : db.collection_at(i).find_all())
            d->set_int("migrated", 1);
    }
}

static void mig_step2(utinydb::Database &db)
{
    for (int i = 0; i < db.collection_count(); i++) {
        for (utinydb::Doc *d : db.collection_at(i).find_all())
            d->set_int("step", 2);
    }
}

static void mig_step3(utinydb::Database &db)
{
    for (int i = 0; i < db.collection_count(); i++) {
        for (utinydb::Doc *d : db.collection_at(i).find_all())
            d->set_int("step", 3);
    }
}

static void mig_noop(utinydb::Database &) {}

static void test_mig_version_property()
{
    utinydb::Database::clear_migrations();
    auto db = utinydb::Database::memory();
    MGCHECK(db->version() == 1);
    MGCHECK(utinydb::FORMAT_VERSION == 1);
}

static void test_mig_one_shot()
{
    utinydb::Database::clear_migrations();
    auto db = utinydb::Database::memory();
    utinydb::Doc a;
    a.set_str("name", "A");
    (void)db->collection("users").insert(a);

    MGCHECK(db->migrate(2, mig_add_flag) == 2);
    MGCHECK(db->version() == 2);
    auto *u = db->find_collection("users");
    MGCHECK(u && u->count() == 1);
    if (u && u->count() == 1) {
        MGCHECK(u->find_all()[0]->get_int("migrated") == 1);
    }
}

static void test_mig_registered_chain()
{
    utinydb::Database::clear_migrations();
    auto db = utinydb::Database::memory();
    utinydb::Doc a;
    a.set_str("name", "A");
    (void)db->collection("users").insert(a);

    utinydb::Database::register_migration(1, 2, mig_step2);
    utinydb::Database::register_migration(2, 3, mig_step3);
    MGCHECK(db->migrate(3) == 3);
    MGCHECK(db->version() == 3);
    auto *u = db->find_collection("users");
    MGCHECK(u && u->count() == 1);
    if (u && u->count() == 1) {
        MGCHECK(u->find_all()[0]->get_int("step") == 3);
    }
    utinydb::Database::clear_migrations();   /* test isolation */
}

static void test_mig_downwards_rejected()
{
    utinydb::Database::clear_migrations();
    auto db = utinydb::Database::memory();
    bool threw = false;
    try {
        db->migrate(0, mig_noop);
    } catch (const utinydb::MigrationError &) {
        threw = true;
    }
    MGCHECK(threw);
    MGCHECK(db->version() == 1);             /* unchanged */
}

static void test_mig_missing_link()
{
    utinydb::Database::clear_migrations();
    auto db = utinydb::Database::memory();
    bool threw = false;
    try {
        db->migrate(5);
    } catch (const utinydb::MigrationError &) {
        threw = true;
    }
    MGCHECK(threw);
    MGCHECK(db->version() == 1);
}

static void test_mig_auto_on_open()
{
    utinydb::Database::clear_migrations();
    const std::string path = "/tmp/utinydb_test_mig_cpp_auto.json";
    fs::remove(path);

    {
        auto db = utinydb::Database::open(path);
        MGCHECK(db != nullptr);
        utinydb::Doc a;
        a.set_str("name", "A");
        (void)db->collection("users").insert(a);
        MGCHECK(db->save());
    }

    utinydb::Database::register_migration(1, 2, mig_add_flag);
    utinydb::OpenOptions opts;
    opts.auto_migrate = true;
    auto db2 = utinydb::Database::open(path, opts);
    MGCHECK(db2 != nullptr);
    if (db2) {
        MGCHECK(db2->version() == 2);
        auto *u = db2->find_collection("users");
        MGCHECK(u && u->count() == 1);
        if (u && u->count() == 1) {
            MGCHECK(u->find_all()[0]->get_int("migrated") == 1);
        }
    }
    utinydb::Database::clear_migrations();
    fs::remove(path);
}

static void test_mig_persists_version()
{
    utinydb::Database::clear_migrations();
    const std::string path = "/tmp/utinydb_test_mig_cpp_persist.json";
    fs::remove(path);

    {
        auto db = utinydb::Database::open(path);
        MGCHECK(db != nullptr);
        utinydb::Doc a;
        a.set_str("name", "A");
        (void)db->collection("users").insert(a);
        MGCHECK(db->migrate(2, mig_noop) == 2);
    }   /* close -> dirty save writes version 2 */

    std::string json;
    {
        std::ifstream in(path);
        MGCHECK(in.good());
        json.assign(std::istreambuf_iterator<char>(in),
                    std::istreambuf_iterator<char>());
    }
    MGCHECK(json.find("\"version\": 2") != std::string::npos);
    fs::remove(path);
}
