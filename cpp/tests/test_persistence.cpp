/*
 * test_persistence.cpp — JSON persistence tests
 */

#include <filesystem>
#include <fstream>

using namespace utinydb;
namespace fs = std::filesystem;

static void test_save_and_reload(void)
{
    const char *path = "/tmp/utinydb_cpp_test_save.json";
    fs::remove(path);

    /* Write */
    {
        auto db = Database::open(path, true, false);
        auto& users = db->collection("users");

        Doc d;
        d.set_str("name", "Alice");
        d.set_int("age", 25);
        d.set_dbl("score", 95.5);
        d.set_bool("active", true);
        users.insert(d);

        d = Doc();
        d.set_str("name", "Bob");
        d.set_int("age", 30);
        users.insert(d);

        db->save();
    }

    /* Read back */
    {
        auto db = Database::open(path);
        auto& users = db->collection("users");

        ASSERT_EQ(users.count(), 2, "reloaded 2 docs");

        Doc *alice = users.get(1);
        ASSERT_NOT_NULL(alice, "alice loaded");
        ASSERT(strcmp(alice->get_str("name"), "Alice") == 0, "name Alice");
        ASSERT_EQ((int)alice->get_int("age"), 25, "age 25");
        ASSERT(alice->get_dbl("score") > 95.0, "score 95.5");
        ASSERT_EQ((int)alice->get_bool("active"), 1, "active true");

        Doc *bob = users.get(2);
        ASSERT_NOT_NULL(bob, "bob loaded");
        ASSERT(strcmp(bob->get_str("name"), "Bob") == 0, "name Bob");
    }

    fs::remove(path);
}

static void test_auto_save(void)
{
    const char *path = "/tmp/utinydb_cpp_test_autosave.json";
    fs::remove(path);

    {
        auto db = Database::open(path, true, true); /* auto_save=true */
        auto& users = db->collection("users");

        Doc d;
        d.set_str("name", "Alice");
        users.insert(d);

        /* File should exist now (auto-saved) */
        ASSERT(fs::exists(path), "file created by auto_save");
    }

    /* Verify content */
    {
        auto db = Database::open(path);
        auto& users = db->collection("users");
        ASSERT_EQ(users.count(), 1, "auto-saved 1 doc");
    }

    fs::remove(path);
}

static void test_export(void)
{
    const char *path = "/tmp/utinydb_cpp_test_export.json";
    fs::remove(path);

    auto db = Database::memory();
    auto& users = db->collection("users");

    Doc d;
    d.set_str("name", "Alice");
    users.insert(d);

    bool ok = db->export_to(path);
    ASSERT_EQ((int)ok, 1, "export succeeded");
    ASSERT(fs::exists(path), "export file exists");

    /* Verify */
    {
        auto db2 = Database::open(path);
        auto& users2 = db2->collection("users");
        ASSERT_EQ(users2.count(), 1, "exported 1 doc");
    }

    fs::remove(path);
}

static void test_reload(void)
{
    const char *path = "/tmp/utinydb_cpp_test_reload.json";
    fs::remove(path);

    {
        auto db = Database::open(path, true, false);
        auto& users = db->collection("users");

        Doc d;
        d.set_str("name", "Alice");
        users.insert(d);
        db->save();

        /* Modify via another db instance */
        {
            auto db2 = Database::open(path, true, false);
            auto& u2 = db2->collection("users");
            Doc d2;
            d2.set_str("name", "Bob");
            u2.insert(d2);
            db2->save();
        }

        /* Reload original */
        db->reload();
        auto& users2 = db->collection("users");
        ASSERT_EQ(users2.count(), 2, "reloaded 2 docs");
    }

    fs::remove(path);
}

static void test_in_memory(void)
{
    auto db = Database::memory();
    auto& col = db->collection("test");

    Doc d;
    d.set_int("x", 42);
    col.insert(d);

    ASSERT_EQ(col.count(), 1, "in-memory works");
}

static void test_json_special_chars(void)
{
    const char *path = "/tmp/utinydb_cpp_test_special.json";
    fs::remove(path);

    {
        auto db = Database::open(path, true, false);
        auto& col = db->collection("data");
        Doc d;
        d.set_str("text", "line1\nline2\ttab \"quoted\" back\\slash");
        col.insert(d);
        db->save();
    }

    {
        auto db = Database::open(path);
        auto& col = db->collection("data");
        Doc *doc = col.get(1);
        ASSERT_NOT_NULL(doc, "special chars doc loaded");
        const char *text = doc->get_str("text");
        ASSERT_NOT_NULL(text, "text field exists");
        ASSERT(strstr(text, "line1\nline2") != nullptr, "newline preserved");
        ASSERT(strstr(text, "\"quoted\"") != nullptr, "quotes preserved");
        ASSERT(strstr(text, "back\\slash") != nullptr, "backslash preserved");
    }

    fs::remove(path);
}

static void test_null_values(void)
{
    const char *path = "/tmp/utinydb_cpp_test_null.json";
    fs::remove(path);

    {
        auto db = Database::open(path, true, false);
        auto& col = db->collection("data");
        Doc d;
        d.set_str("name", "Alice");
        d.set_null("email");
        col.insert(d);
        db->save();
    }

    {
        auto db = Database::open(path);
        auto& col = db->collection("data");
        Doc *doc = col.get(1);
        ASSERT_NOT_NULL(doc, "null doc loaded");
        ASSERT_EQ((int)doc->get_type("email"), (int)ValType::Null,
                  "email is null");
        ASSERT(doc->has("email"), "email field exists");
    }

    fs::remove(path);
}

/* ---- bool save/reload status (item: politique d'erreurs) ---- */

static void test_save_reload_status(void)
{
    using namespace utinydb;
    namespace fs = std::filesystem;

    std::string path = "test_status.json";
    fs::remove(path);
    {
        auto db = Database::open(path);
        ASSERT_NOT_NULL(db.get(), "open ok");
        Doc d;
        d.set_str("name", "x");
        db->collection("c").insert(d);
        ASSERT(db->save(), "save ok -> true");
        ASSERT(db->reload(), "reload valid file -> true");
    }

    /* invalid content: reload -> false + predictable empty state */
    {
        std::ofstream out(path);
        out << "{ this is not json";
        out.close();
    }
    {
        auto db = Database::open(path);
        ASSERT_NOT_NULL(db.get(), "open on invalid file still works");
        ASSERT_EQ(db->collection_count(), 0, "invalid content -> empty db");
        ASSERT(!db->reload(), "reload invalid -> false");
        ASSERT_EQ(db->collection_count(), 0, "still empty after failed reload");
        ASSERT(db->save(), "save after failure works");
    }
    fs::remove(path);
}

/* ---- open() nullptr only for unusable paths (item) ---- */

static void test_open_unusable_path(void)
{
    using namespace utinydb;
    namespace fs = std::filesystem;

    /* a directory is not a database file */
    fs::create_directory("test_not_a_file");
    auto db = Database::open("test_not_a_file");
    ASSERT_NULL(db.get(), "directory -> nullptr");
    fs::remove("test_not_a_file");

    /* missing parent directory -> nullptr */
    auto db2 = Database::open("no_such_dir/data.json");
    ASSERT_NULL(db2.get(), "missing parent -> nullptr");

    /* oversize file guard via OpenOptions */
    std::string big = "test_big.json";
    {
        std::ofstream out(big);
        for (int i = 0; i < 1000; i++) out << "x";
    }
    OpenOptions ro;
    ro.max_file_bytes = 100;
    auto db3 = Database::open(big, ro);
    ASSERT_NULL(db3.get(), "oversize -> nullptr");
    fs::remove(big);
}

/* ---- read-only mode (item) ---- */

static void test_read_only(void)
{
    using namespace utinydb;
    namespace fs = std::filesystem;

    std::string path = "test_ro.json";
    fs::remove(path);
    {
        auto db = Database::open(path);
        Doc d;
        d.set_str("name", "x");
        db->collection("c").insert(d);
        ASSERT(db->save(), "seed save");
    }
    OpenOptions opts;
    opts.read_only = true;
    auto db = Database::open(path, opts);
    ASSERT_NOT_NULL(db.get(), "read-only open ok");
    ASSERT(db->reload(), "read-only reload ok");
    ASSERT(!db->save(), "read-only save -> false");
    ASSERT(!db->last_save_ok(), "last_save_ok false");
    ASSERT(!db->compact(), "read-only compact -> false");
    /* in-memory edits still work, they just never hit the disk */
    Doc d2;
    d2.set_str("name", "y");
    db->collection("c").insert(d2);
    ASSERT(db->is_dirty(), "edit marks dirty");
    db.reset();   /* dtor skips save in read-only mode */
    {
        std::ifstream in(path);
        std::string content((std::istreambuf_iterator<char>(in)),
                             std::istreambuf_iterator<char>());
        ASSERT(content.find("\"y\"") == std::string::npos,
               "read-only db never wrote the disk");
    }
    fs::remove(path);
}

/* ---- backup (item) ---- */

static void test_backup(void)
{
    using namespace utinydb;
    namespace fs = std::filesystem;

    std::string path = "test_bak.json";
    std::string bak = "test_bak.json.bak";
    fs::remove(path);
    fs::remove(bak);

    OpenOptions opts;
    opts.backup = true;
    {
        auto db = Database::open(path, opts);
        Doc d;
        d.set_str("v", "first");
        db->collection("c").insert(d);   /* auto-save creates the file */
        ASSERT(fs::exists(path), "file written");
        ASSERT(!fs::exists(bak), "no bak before the first overwrite");
        Doc d2;
        d2.set_str("v", "second");
        db->collection("c").insert(d2);  /* auto-save overwrites -> bak */
        ASSERT(fs::exists(bak), ".bak exists after overwrite");
    }
    /* .bak holds the PREVIOUS content (one save behind) */
    {
        std::ifstream in(bak);
        std::string content((std::istreambuf_iterator<char>(in)),
                             std::istreambuf_iterator<char>());
        ASSERT(content.find("first") != std::string::npos, "bak has old content");
        ASSERT(content.find("second") == std::string::npos, "bak is not current");
    }
    fs::remove(path);
    fs::remove(bak);
}

/* ---- batch: one save for many writes (item: auto-save par lots) ---- */

static void test_batch_single_save(void)
{
    using namespace utinydb;
    namespace fs = std::filesystem;

    std::string path = "test_batch.json";
    fs::remove(path);
    {
        auto db = Database::open(path);
        Doc d;
        d.set_str("v", "seed");
        db->collection("c").insert(d);
        ASSERT(db->save(), "seed saved");

        /* auto_save is ON, but a batch defers the write until end_batch */
        db->begin_batch();
        Doc a; a.set_str("v", "a");
        Doc b; b.set_str("v", "b");
        db->collection("c").insert(a);
        db->collection("c").insert(b);
        {
            std::ifstream in(path);
            std::string content((std::istreambuf_iterator<char>(in)),
                                 std::istreambuf_iterator<char>());
            ASSERT(content.find("\"a\"") == std::string::npos,
                   "no write while batch is open");
        }
        ASSERT(db->end_batch(), "end_batch flushes");
        {
            std::ifstream in(path);
            std::string content((std::istreambuf_iterator<char>(in)),
                                 std::istreambuf_iterator<char>());
            ASSERT(content.find("\"a\"") != std::string::npos, "batch written");
            ASSERT(content.find("\"b\"") != std::string::npos, "batch written 2");
        }
        ASSERT(!db->is_dirty(), "clean after end_batch");

        /* insert_many with auto_save: one logical save, ids returned */
        std::vector<Doc> many(5);
        auto ids = db->collection("c").insert_many(many);
        ASSERT_EQ((int)ids.size(), 5, "insert_many ids");
        ASSERT(!db->is_dirty(), "insert_many flushed");
    }
    fs::remove(path);
}

/* ---- auto_save OFF: destructor flushes pending changes ---- */

static void test_auto_save_off_dtor_flush(void)
{
    using namespace utinydb;
    namespace fs = std::filesystem;

    std::string path = "test_asoff.json";
    fs::remove(path);
    {
        OpenOptions opts;
        opts.auto_save = false;
        auto db = Database::open(path, opts);
        ASSERT_NOT_NULL(db.get(), "open");
        Doc d;
        d.set_str("v", "late");
        db->collection("c").insert(d);
        ASSERT(db->is_dirty(), "dirty while auto_save off");
        ASSERT(!fs::exists(path), "nothing written yet");
    }   /* dtor flushes pending changes */
    ASSERT(fs::exists(path), "dtor wrote the pending change");
    {
        std::ifstream in(path);
        std::string content((std::istreambuf_iterator<char>(in)),
                             std::istreambuf_iterator<char>());
        ASSERT(content.find("late") != std::string::npos, "dtor content ok");
    }
    fs::remove(path);
}

/* ---- compact (item) ---- */

static void test_compact(void)
{
    using namespace utinydb;
    namespace fs = std::filesystem;

    std::string path = "test_compact.json";
    fs::remove(path);
    auto db = Database::open(path);
    for (int i = 0; i < 3; i++) {
        Doc d;
        d.set_str("pad", std::string(50, 'x'));
        db->collection("c").insert(d);
    }
    ASSERT(db->save(), "save (pretty)");
    ASSERT(db->compact(), "compact ok");
    ASSERT(!db->is_dirty(), "compact clears dirty");
    ASSERT(db->last_save_ok(), "compact status");
    {
        std::ifstream in(path);
        std::string content((std::istreambuf_iterator<char>(in)),
                             std::istreambuf_iterator<char>());
        ASSERT(content.find('\n') == std::string::npos, "compact = no newlines");
        ASSERT(content.find("  \"") == std::string::npos, "compact = no indent");
    }
    /* file still valid */
    ASSERT(db->reload(), "reload after compact");
    ASSERT_EQ(db->collection("c").count(), 3, "data intact");

    /* compact is a no-op for in-memory dbs (still true) */
    auto mem = Database::memory();
    mem->collection("c").insert(Doc());
    ASSERT(mem->compact(), "memory compact -> true");
    fs::remove(path);
}

/* ---- export_to status + last_save_ok on bad path ---- */

static void test_save_errors(void)
{
    using namespace utinydb;

    auto db = Database::memory();
    Doc d;
    d.set_str("v", "x");
    db->collection("c").insert(d);

    ASSERT(!db->export_to("no_such_dir/out.json"), "export bad dir -> false");
    ASSERT(db->export_to("test_export_ok.json"), "export ok -> true");

    /* last_save_ok tracks the most recent save attempt */
    std::filesystem::remove("test_export_ok.json");
}
