#include <fstream>
#include <sstream>
#include <string>
#include <type_traits>
#include <vector>
#include <utinydb.hpp>

/* F6 — Indexes & Unique Constraint. Faithful port of
 * c/tests/test_index.c (same 13 tests, python parity). */

using namespace utinydb;

#define CHECK(cond) ASSERT((cond), #cond)

#define CHECK_THROWS(expr, ExType)                                       \
    do {                                                                 \
        bool caught_ = false;                                            \
        try {                                                            \
            (void)(expr);                                                \
        } catch (const ExType &) {                                       \
            caught_ = true;                                              \
        } catch (...) {                                                  \
        }                                                                \
        ASSERT(caught_, ("expected throw " #ExType " from " #expr));     \
    } while (0)

/* two docs: Alice / Bob with unique emails */
static std::unique_ptr<Database> seed_db()
{
    auto db = Database::memory();
    auto &users = db->collection("users");
    Doc a;
    a.set_str("name", "Alice");
    a.set_int("age", 25);
    a.set_str("email", "a@mail.com");
    users.insert(a);
    Doc b;
    b.set_str("name", "Bob");
    b.set_int("age", 30);
    b.set_str("email", "b@mail.com");
    users.insert(b);
    return db;
}

static void test_create_index(void)
{
    auto db = seed_db();
    auto &users = db->collection("users");
    users.create_index("email");
    CHECK(users.indexes().size() == 1);
}

static void test_index_find(void)
{
    auto db = seed_db();
    auto &users = db->collection("users");
    users.create_index("email");

    Doc cond;
    cond.set_str("email", "a@mail.com");
    auto r = users.find(cond);
    CHECK(r.size() == 1);
    if (r.size() == 1)
        CHECK(std::string(r[0]->get_str("name")) == "Alice");
}

static void test_unique_index(void)
{
    auto db = seed_db();
    auto &users = db->collection("users");
    users.create_unique_index("email");

    Doc dup;
    dup.set_str("name", "Charlie");
    dup.set_str("email", "a@mail.com");
    CHECK_THROWS(users.insert(dup), UniqueError);
    CHECK(users.doc_count() == 2);          /* nothing stored */
}

static void test_drop_index(void)
{
    auto db = seed_db();
    auto &users = db->collection("users");
    users.create_index("email");
    CHECK(users.indexes().size() == 1);
    users.drop_index("email");
    CHECK(users.indexes().empty());
}

static void test_composite_index(void)
{
    auto db = seed_db();
    auto &users = db->collection("users");
    users.create_index(std::vector<std::string>{"name", "age"});
    CHECK(users.indexes().size() == 1);
}

static void test_index_same_results(void)
{
    auto db = seed_db();
    auto &users = db->collection("users");

    Doc cond;
    cond.set_str("email", "a@mail.com");
    auto r1 = users.find(cond);             /* without index */

    users.create_index("email");
    auto r2 = users.find(cond);             /* with index */

    CHECK(r1.size() == r2.size());
    if (r1.size() == 1 && r2.size() == 1)
        CHECK(std::string(r1[0]->get_str("name")) ==
              std::string(r2[0]->get_str("name")));
}

/* UniqueError IS-A ConstraintError (python hierarchy). */
static void test_unique_is_constraint_error(void)
{
    static_assert(std::is_base_of<ConstraintError, UniqueError>::value,
                  "UniqueError must derive from ConstraintError");
    auto db = Database::memory();
    auto &users = db->collection("users");
    Doc a;
    a.set_str("email", "x@y.z");
    users.insert(a);
    Doc b;
    b.set_str("email", "x@y.z");
    users.insert(b);

    /* creating a unique index on violating data reports the
     * ConstraintError base (python ConstraintError at create) */
    CHECK_THROWS(users.create_unique_index("email"), ConstraintError);
}

static void test_unique_index_on_existing_data(void)
{
    auto db = Database::memory();
    auto &users = db->collection("users");
    Doc a;
    a.set_str("email", "a@b.c");
    users.insert(a);
    Doc b;
    b.set_str("email", "a@b.c");
    users.insert(b);

    CHECK_THROWS(users.create_unique_index("email"), ConstraintError);
    CHECK(users.indexes().empty());         /* NOT stored (python) */
}

static void test_unique_survives_reload(void)
{
    const std::string path = "/tmp/u_cpp_idx_reload.json";
    std::remove(path.c_str());

    {
        auto db1 = Database::open(path, false, false);
        auto &users = db1->collection("users");
        users.create_unique_index("email");
        Doc a;
        a.set_str("email", "a@b.c");
        users.insert(a);
        CHECK(db1->save());
    }

    auto db2 = Database::open(path);
    CHECK(db2 != nullptr);
    if (db2) {
        auto &u2 = db2->collection("users");
        auto infos = u2.indexes();
        CHECK(infos.size() == 1);
        if (infos.size() == 1) {
            CHECK(infos[0].unique == true);
            CHECK(infos[0].fields.size() == 1);
            CHECK(infos[0].fields[0] == "email");
        }
        /* unique still enforced after reload */
        Doc dup;
        dup.set_str("email", "a@b.c");
        CHECK_THROWS(u2.insert(dup), UniqueError);
    }
    std::remove(path.c_str());
}

/* C++ open() policy: invalid content (unique violation during
 * restore) loads as an EMPTY database (documented). */
static void test_manual_unique_violation_detected_on_reload(void)
{
    const std::string path = "/tmp/u_cpp_idx_corrupt.json";
    std::remove(path.c_str());

    /* hand-written file: duplicate emails + declared unique index */
    {
        std::ofstream f(path);
        f << "{\n"
             "  \"_meta\": {\n"
             "    \"version\": 1,\n"
             "    \"indexes\": {\n"
             "      \"users\": [\n"
             "        {\"fields\": [\"email\"], \"unique\": true}\n"
             "      ]\n"
             "    }\n"
             "  },\n"
             "  \"users\": [\n"
             "    {\"email\": \"a@b.c\", \"_id\": 1},\n"
             "    {\"email\": \"a@b.c\", \"_id\": 2}\n"
             "  ]\n"
             "}\n";
    }

    /* open refuses the content: empty database, no half-restore */
    auto db = Database::open(path);
    CHECK(db != nullptr);                   /* path itself is usable */
    if (db) CHECK(db->collection_count() == 0);
    std::remove(path.c_str());
}

static void test_index_on_nested_field(void)
{
    auto db = Database::memory();
    auto &users = db->collection("users");

    Doc a;
    a.set_str("name", "Alice");
    Doc ca;
    ca.set_int("views", 10);
    a.set_object("counters", ca);
    users.insert(a);

    Doc b;
    b.set_str("name", "Bob");
    Doc cb;
    cb.set_int("views", 10);
    b.set_object("counters", cb);
    users.insert(b);

    users.create_index("counters.views");

    Doc cond;
    Doc sub;
    sub.set_int("views", 10);
    cond.set_object("counters", sub);
    auto r = users.find(cond);
    CHECK(r.size() == 2);                   /* both docs */
}

static void test_export_includes_meta(void)
{
    const std::string path = "/tmp/u_cpp_idx_export.json";
    std::remove(path.c_str());

    {
        auto db = Database::open(path, false, false);
        auto &users = db->collection("users");
        users.create_index("name");
        Doc a;
        a.set_str("name", "Alice");
        users.insert(a);
        CHECK(db->save());
    }

    std::ifstream in(path);
    std::ostringstream ss;
    ss << in.rdbuf();
    std::string json = ss.str();
    CHECK(json.find("\"_meta\"") != std::string::npos);
    CHECK(json.find("\"indexes\"") != std::string::npos);
    CHECK(json.find("\"users\"") != std::string::npos);
    CHECK(json.find("\"name\"") != std::string::npos);
    CHECK(json.find("\"unique\": false") != std::string::npos);
    std::remove(path.c_str());
}

static void test_import_merge_keeps_local(void)
{
    const std::string src = "/tmp/u_cpp_idx_src.json";
    std::remove(src.c_str());

    /* source file: users with a doc, NO indexes */
    {
        auto sdb = Database::open(src, false, false);
        auto &susers = sdb->collection("users");
        Doc a;
        a.set_str("name", "Alice");
        susers.insert(a);
        CHECK(sdb->save());
    }

    /* target keeps its own local index across the import */
    auto db = Database::memory();
    auto &users = db->collection("users");
    users.create_index("name");
    CHECK(db->import_from(src, ImportMode::Merge));

    auto infos = users.indexes();
    CHECK(infos.size() == 1);
    if (infos.size() == 1) {
        CHECK(infos[0].unique == false);
        CHECK(infos[0].fields[0] == "name");
    }
    CHECK(users.doc_count() == 1);
    std::remove(src.c_str());
}
