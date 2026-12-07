/*
 * test_format.cpp — atomic save, _meta format, _id policy (transversal)
 */

#include <cstdio>
#include <fstream>
#include <sstream>
#include <filesystem>

static std::string read_file(const std::string& path)
{
    std::ifstream in(path);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

static bool file_exists(const std::string& path)
{
    return std::filesystem::exists(path);
}

static void test_save_is_atomic_no_tmp_left(void)
{
    const std::string path = "/tmp/utinydb_cpp_atomic.json";
    std::filesystem::remove(path);
    std::filesystem::remove(path + ".tmp");

    {
        auto db = utinydb::Database::open(path, true, false);
        auto& users = db->collection("users");
        utinydb::Doc d;
        d.set_str("name", "Alice");
        users.insert(d);
        db->save();
    }

    ASSERT(file_exists(path), "target file exists");
    ASSERT(!file_exists(path + ".tmp"), "no .tmp left behind");

    std::string content = read_file(path);
    ASSERT(content.find("\"_meta\"") != std::string::npos, "_meta in file");
    ASSERT(content.find("\"version\"") != std::string::npos, "version in file");

    std::filesystem::remove(path);
}

static void test_meta_not_a_collection(void)
{
    const std::string path = "/tmp/utinydb_cpp_meta.json";
    std::filesystem::remove(path);

    {
        auto db = utinydb::Database::open(path, true, false);
        auto& users = db->collection("users");
        utinydb::Doc d;
        d.set_str("name", "Alice");
        users.insert(d);
        db->save();
    }

    auto db = utinydb::Database::open(path);
    ASSERT_EQ(db->collection_count(), 1, "only 'users' (not _meta)");
    auto& users = db->collection("users");
    ASSERT_EQ(users.count(), 1, "doc survived");
    std::filesystem::remove(path);
}

static void test_newer_version_rejected(void)
{
    const std::string path = "/tmp/utinydb_cpp_newver.json";
    {
        std::ofstream out(path);
        out << "{\"_meta\": {\"version\": 99}, \"users\": []}";
    }
    auto db = utinydb::Database::open(path);
    ASSERT_EQ(db->collection_count(), 0, "newer format → empty database");
    std::filesystem::remove(path);
}

static void test_duplicate_id_rejected(void)
{
    const std::string path = "/tmp/utinydb_cpp_dupid.json";
    {
        std::ofstream out(path);
        out << "{\"users\": [{\"_id\": 1, \"a\": 1}, {\"_id\": 1, \"a\": 2}]}";
    }
    auto db = utinydb::Database::open(path);
    ASSERT_EQ(db->collection_count(), 0, "duplicate _id → empty database");
    std::filesystem::remove(path);
}

static void test_bad_id_rejected(void)
{
    const std::string path = "/tmp/utinydb_cpp_badid.json";
    {
        std::ofstream out(path);
        out << "{\"users\": [{\"_id\": 0, \"a\": 1}]}";
    }
    auto db = utinydb::Database::open(path);
    ASSERT_EQ(db->collection_count(), 0, "_id 0 → empty database");
    std::filesystem::remove(path);
}

static void test_missing_id_repaired(void)
{
    const std::string path = "/tmp/utinydb_cpp_repairid.json";
    {
        std::ofstream out(path);
        out << "{\"users\": [{\"name\": \"A\"}, {\"name\": \"B\"}]}";
    }
    auto db = utinydb::Database::open(path);
    auto& users = db->collection("users");
    ASSERT_EQ(users.count(), 2, "2 docs loaded");
    ASSERT_NOT_NULL(users.get(1), "repaired _id 1");
    ASSERT_NOT_NULL(users.get(2), "repaired _id 2");

    utinydb::Doc d;
    d.set_str("name", "C");
    utinydb::Doc& ins = users.insert(d);
    ASSERT_EQ(ins.id(), 3, "next_id continues at 3");
    std::filesystem::remove(path);
}

static void test_meta_reserved_name_throws(void)
{
    auto db = utinydb::Database::memory();
    bool threw = false;
    try {
        db->collection("_meta");
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    ASSERT(threw, "_meta is reserved");

    threw = false;
    try {
        db->collection("");
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    ASSERT(threw, "empty name rejected");
}

static void test_insert_ignores_user_id(void)
{
    auto db = utinydb::Database::memory();
    auto& users = db->collection("users");
    utinydb::Doc d;
    d.set_int("_id", 42);
    d.set_str("name", "A");
    utinydb::Doc& ins = users.insert(d);
    ASSERT_EQ(ins.id(), 1, "user _id ignored");
    ASSERT_EQ(static_cast<int>(ins.get_int("_id")), 1, "_id field rewritten");
    ASSERT(users.get(42) == nullptr, "id 42 does not exist");
}

static void test_update_cannot_change_id(void)
{
    auto db = utinydb::Database::memory();
    auto& users = db->collection("users");
    utinydb::Doc d;
    d.set_str("name", "A");
    users.insert(d);

    utinydb::Doc data;
    data.set_int("_id", 99);
    data.set_str("name", "B");
    int n = users.update(utinydb::Doc(), data);
    ASSERT_EQ(n, 1, "update matched");
    utinydb::Doc *got = users.get(1);
    ASSERT_NOT_NULL(got, "doc still at id 1");
    ASSERT_EQ(static_cast<int>(got->get_int("_id")), 1, "_id unchanged");
    ASSERT(users.get(99) == nullptr, "id 99 does not exist");
}

static void test_cross_language_meta_file(void)
{
    /* A file written by the Python/C implementations (with _meta) loads. */
    const std::string path = "/tmp/utinydb_cpp_xlang.json";
    {
        std::ofstream out(path);
        out << "{\n"
               "  \"_meta\": {\"version\": 1, \"indexes\": {}},\n"
               "  \"users\": [\n"
               "    {\"_id\": 1, \"name\": \"Alice\"}\n"
               "  ]\n"
               "}\n";
    }
    auto db = utinydb::Database::open(path);
    ASSERT_EQ(db->collection_count(), 1, "_meta not a collection");
    auto& users = db->collection("users");
    ASSERT_EQ(users.count(), 1, "1 doc");
    std::filesystem::remove(path);
}

static void test_export_atomic_and_reloadable(void)
{
    const std::string path = "/tmp/utinydb_cpp_export.json";
    std::filesystem::remove(path);

    auto db = utinydb::Database::memory();
    auto& users = db->collection("users");
    utinydb::Doc d;
    d.set_str("name", "Alice");
    users.insert(d);
    ASSERT(db->export_to(path), "export succeeds");
    ASSERT(file_exists(path), "export file exists");
    ASSERT(!file_exists(path + ".tmp"), "export left no tmp");

    auto db2 = utinydb::Database::open(path);
    ASSERT_EQ(db2->collection("users").count(), 1, "exported doc loads");
    std::filesystem::remove(path);
}
