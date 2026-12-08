/*
 * test_jsonl.cpp — JSONL roundtrip + Database.import_from
 * (python to_jsonl / from_jsonl / import_from parity).
 */

#include <cstdio>
#include <fstream>
#include <sstream>

static void jsonl_write_text(const std::string& path,
                             const std::string& text)
{
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f << text;
}

static int jsonl_count_lines(const std::string& path)
{
    std::ifstream f(path, std::ios::binary);
    if (!f) return -1;
    std::string all((std::istreambuf_iterator<char>(f)),
                    std::istreambuf_iterator<char>());
    int lines = 0;
    for (char c : all)
        if (c == '\n') lines++;
    if (!all.empty() && all.back() != '\n') lines++;
    return lines;
}

static void test_jsonl_roundtrip(void)
{
    auto db = Database::memory();
    auto& col = db->collection("users");

    Doc a;
    a.set_int("age", 33);
    a.set_str("name", "alice");
    Doc meta;
    meta.set_int("visits", 7);
    a.set_object("meta", meta);
    col.insert(a);
    Doc b;
    b.set_bool("active", true);
    col.insert(b);

    std::string path = "tmp_jsonl_roundtrip.jsonl";
    ASSERT(col.to_jsonl(path), "to_jsonl");
    ASSERT_EQ(jsonl_count_lines(path), 2, "one line per doc");

    col.clear();
    ASSERT_EQ(col.count(), 0, "cleared");

    int n = col.from_jsonl(path, ImportMode::Merge, true);
    ASSERT_EQ(n, 2, "2 rows processed");
    ASSERT_EQ(col.count(), 2, "docs restored");

    Doc* got = col.get(1);
    ASSERT(got != nullptr, "id 1 present");
    if (got) {
        ASSERT_EQ((int)got->get_int("age"), 33, "age kept");
        ASSERT(got->has("name") &&
               std::string(got->get_str("name")) == "alice",
               "name kept");
        auto m = got->get_object("meta");
        ASSERT(m != nullptr && (int)m->get_int("visits") == 7,
               "nested doc kept");
    }
    Doc* got2 = col.get(2);
    ASSERT(got2 != nullptr && got2->get_bool("active"),
           "id 2 kept");

    std::remove(path.c_str());
}

static void test_jsonl_modes(void)
{
    std::string path = "tmp_jsonl_modes.jsonl";
    jsonl_write_text(path,
                     "{\"_id\": 1, \"x\": 10}\n"
                     "{\"_id\": 2, \"x\": 20}\n");

    auto db = Database::memory();
    auto& col = db->collection("t");
    Doc seed;
    seed.set_int("x", 999);
    col.insert(seed);                    /* gets _id 1 */
    ASSERT_EQ(col.get(1) != nullptr, true, "seed has id 1");

    /* merge: existing id 1 kept, missing id 2 inserted */
    int n = col.from_jsonl(path, ImportMode::Merge, true);
    ASSERT_EQ(n, 2, "merge processes both rows");
    ASSERT_EQ(col.count(), 2, "merge keeps existing + inserts new");
    ASSERT_EQ((int)col.get(1)->get_int("x"), 999, "merge keeps x");
    ASSERT_EQ((int)col.get(2)->get_int("x"), 20,
              "merge inserts missing id");

    /* upsert: id 1 updated in place */
    n = col.from_jsonl(path, ImportMode::Upsert, true);
    ASSERT_EQ(n, 2, "upsert processes both rows");
    ASSERT_EQ(col.count(), 2, "upsert does not duplicate");
    ASSERT_EQ((int)col.get(1)->get_int("x"), 10, "upsert updates");
    ASSERT_EQ((int)col.get(2)->get_int("x"), 20, "upsert keeps id 2");

    /* replace: clears first */
    Doc extra;
    extra.set_int("x", 12345);
    col.insert(extra);
    ASSERT_EQ(col.count(), 3, "extra doc added");
    n = col.from_jsonl(path, ImportMode::Replace, true);
    ASSERT_EQ(n, 2, "replace processes rows");
    ASSERT_EQ(col.count(), 2, "replace cleared target");
    ASSERT_EQ((int)col.get(1)->get_int("x"), 10,
              "replace reloaded rows");

    /* invalid mode */
    n = col.from_jsonl(path, static_cast<ImportMode>(77), true);
    ASSERT_EQ(n, -1, "invalid mode rejected");

    std::remove(path.c_str());
}

static void test_jsonl_errors(void)
{
    auto db = Database::memory();
    auto& col = db->collection("t");

    int n = col.from_jsonl("tmp_jsonl_does_not_exist.jsonl",
                           ImportMode::Merge, true);
    ASSERT_EQ(n, -1, "missing file rejected");

    std::string bad = "tmp_jsonl_bad.jsonl";
    jsonl_write_text(bad,
                     "{\"_id\": 1, \"ok\": true}\n{not json}\n");
    n = col.from_jsonl(bad, ImportMode::Merge, true);
    ASSERT_EQ(n, -1, "bad line rejected");
    ASSERT_EQ(col.count(), 0, "atomic: nothing applied");
    std::remove(bad.c_str());

    std::string arr = "tmp_jsonl_arr.jsonl";
    jsonl_write_text(arr, "[1, 2, 3]\n");
    n = col.from_jsonl(arr, ImportMode::Merge, true);
    ASSERT_EQ(n, -1, "array line rejected");
    std::remove(arr.c_str());

    std::string blank = "tmp_jsonl_blank.jsonl";
    jsonl_write_text(blank, "\n\n{\"_id\": 5, \"v\": 1}\n\n  \n");
    n = col.from_jsonl(blank, ImportMode::Merge, true);
    ASSERT_EQ(n, 1, "blank lines skipped");
    ASSERT_EQ(col.count(), 1, "row imported");
    ASSERT(col.get(5) != nullptr, "given id 5 kept");
    std::remove(blank.c_str());
}

static void test_jsonl_preserve_id(void)
{
    auto db = Database::memory();
    auto& col = db->collection("t");

    std::string path = "tmp_jsonl_ids.jsonl";
    jsonl_write_text(path,
                     "{\"_id\": 42, \"v\": \"kept\"}\n"
                     "{\"_id\": 0, \"v\": \"auto\"}\n"
                     "{\"v\": \"none\"}\n");

    int n = col.from_jsonl(path, ImportMode::Merge, true);
    ASSERT_EQ(n, 3, "3 rows processed");
    ASSERT_EQ(col.count(), 3, "3 docs");
    ASSERT(col.get(42) != nullptr, "given id 42 kept");
    /* rows 2 and 3 have no valid id -> auto 43, 44 then next = 45
     * (python _import_rows keeps only valid ids) */
    Doc* d1 = col.get(1);
    ASSERT(d1 == nullptr, "no doc with id 1");
    int last = col.count() > 0 ? (int)col.get(44)->id() : -1;
    ASSERT_EQ(last, 44, "auto ids continue past 42");

    Doc fresh;
    fresh.set_str("v", "fresh");
    col.insert(fresh);
    ASSERT_EQ((int)col.get(45)->id(), 45, "auto id follows 44");

    /* preserve_id = false regenerates every id */
    auto& col2 = db->collection("t2");
    n = col2.from_jsonl(path, ImportMode::Merge, false);
    ASSERT_EQ(n, 3, "3 rows (no preserve)");
    ASSERT(col2.get(42) == nullptr, "given id ignored");
    ASSERT_EQ((int)col2.get(1)->id(), 1, "auto id 1");
    ASSERT_EQ((int)col2.get(3)->id(), 3, "auto id 3");

    std::remove(path.c_str());
}

static void test_import_from(void)
{
    /* build the incoming file with two tables */
    std::string path = "tmp_import_from.json";
    std::remove(path.c_str());
    {
        auto src = Database::open(path);
        auto& users = src->collection("users");
        Doc u1;
        u1.set_int("age", 30);
        u1.set_str("name", "new-alice");
        users.insert(u1);
        Doc u2;
        u2.set_int("age", 40);
        users.insert(u2);
        auto& logs = src->collection("logs");
        Doc lg;
        lg.set_str("event", "open");
        logs.insert(lg);
        ASSERT(src->save(), "save source db");
    }

    auto db = Database::memory();
    auto& local = db->collection("keepme");
    auto& users = db->collection("users");
    Doc old;
    old.set_int("age", 1);              /* _id 1, must survive merge */
    users.insert(old);
    Doc extra;
    extra.set_str("k", "v");
    local.insert(extra);

    /* --- merge --- */
    ASSERT(db->import_from(path, ImportMode::Merge), "import merge");
    ASSERT_EQ(users.count(), 2, "merge added missing row");
    ASSERT_EQ((int)users.get(1)->get_int("age"), 1,
              "merge keeps existing");
    ASSERT_EQ((int)users.get(2)->get_int("age"), 40,
              "merge inserts new");
    ASSERT_EQ(local.count(), 1, "unrelated table untouched");
    ASSERT_EQ(db->collection("logs").count(), 1,
              "new table created");

    /* --- upsert --- */
    ASSERT(db->import_from(path, ImportMode::Upsert),
           "import upsert");
    ASSERT_EQ((int)users.get(1)->get_int("age"), 30,
              "upsert updates existing");
    ASSERT_EQ(users.count(), 2, "upsert does not duplicate");
    ASSERT_EQ(local.count(), 1, "keepme still untouched");

    /* --- replace: local tables are gone (clear invalidates every
     * reference -> re-fetch through collection()) --- */
    ASSERT(db->import_from(path, ImportMode::Replace),
           "import replace");
    auto& keep2 = db->collection("keepme");
    auto& users2 = db->collection("users");
    auto& logs2 = db->collection("logs");
    ASSERT_EQ(keep2.count(), 0, "replace clears unrelated tables");
    ASSERT_EQ(users2.count(), 2, "replace loads exactly source");
    ASSERT_EQ(logs2.count(), 1, "logs reloaded");
    ASSERT_EQ((int)users2.get(1)->get_int("age"), 30,
              "replace loaded fresh rows");

    /* --- errors --- */
    ASSERT(!db->import_from("tmp_import_missing.json",
                            ImportMode::Merge),
           "missing file rejected");
    ASSERT(!db->import_from(path, static_cast<ImportMode>(42)),
           "invalid mode rejected");
    std::string bad = "tmp_import_bad.json";
    jsonl_write_text(bad, "{ not json");
    ASSERT(!db->import_from(bad, ImportMode::Merge),
           "bad file rejected");
    std::remove(bad.c_str());

    std::remove(path.c_str());
}
