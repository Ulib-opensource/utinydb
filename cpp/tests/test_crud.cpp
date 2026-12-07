/*
 * test_crud.cpp — CRUD tests for UTinyDB
 */

using namespace utinydb;

/* ---- Insert ---- */

static void test_insert_simple(void)
{
    auto db = Database::memory();
    auto& users = db->collection("users");

    Doc doc;
    doc.set_str("name", "Alice");
    doc.set_int("age", 25);
    Doc& result = users.insert(doc);

    ASSERT_EQ(result.id(), 1, "first id is 1");
    ASSERT_EQ(users.count(), 1, "count is 1");
}

static void test_insert_auto_id(void)
{
    auto db = Database::memory();
    auto& users = db->collection("users");

    Doc d1;
    d1.set_str("name", "A");
    Doc& r1 = users.insert(d1);

    Doc d2;
    d2.set_str("name", "B");
    Doc& r2 = users.insert(d2);

    ASSERT(r1.id() != r2.id(), "distinct ids");
    ASSERT_EQ(users.count(), 2, "count is 2");
}

static void test_insert_many(void)
{
    auto db = Database::memory();
    auto& users = db->collection("users");

    Doc d1; d1.set_str("name", "A");
    Doc d2; d2.set_str("name", "B");
    Doc d3; d3.set_str("name", "C");
    std::vector<Doc> docs = {d1, d2, d3};
    /* insert_many returns the created ids (item: insert_many -> ids) */
    auto ids = users.insert_many(docs);

    ASSERT_EQ((int)ids.size(), 3, "inserted 3");
    ASSERT_EQ(ids[0], 1, "first id is 1");
    ASSERT_EQ(users.count(), 3, "count is 3");
}

/* ---- Find ---- */

static void test_find_all(void)
{
    auto db = Database::memory();
    auto& users = db->collection("users");

    Doc d; d.set_str("name", "A"); users.insert(d);
    d = Doc(); d.set_str("name", "B"); users.insert(d);

    auto all = users.find_all();
    ASSERT_EQ((int)all.size(), 2, "find_all returns 2");
}

static void test_find_by_field(void)
{
    auto db = Database::memory();
    auto& users = db->collection("users");

    Doc d;
    d.set_str("name", "Alice");
    d.set_str("role", "admin");
    users.insert(d);

    d = Doc();
    d.set_str("name", "Bob");
    d.set_str("role", "user");
    users.insert(d);

    Doc q;
    q.set_str("role", "admin");
    auto results = users.find(q);
    ASSERT_EQ((int)results.size(), 1, "found 1 admin");
    ASSERT(strcmp(results[0]->get_str("name"), "Alice") == 0, "found Alice");
}

static void test_find_one(void)
{
    auto db = Database::memory();
    auto& users = db->collection("users");

    Doc d;
    d.set_str("name", "Alice");
    users.insert(d);

    Doc q;
    q.set_str("name", "Alice");
    Doc *found = users.find_one(q);
    ASSERT_NOT_NULL(found, "found Alice");

    q.set_str("name", "ZZZ");
    Doc *miss = users.find_one(q);
    ASSERT(miss == nullptr, "ZZZ not found");
}

static void test_get_by_id(void)
{
    auto db = Database::memory();
    auto& users = db->collection("users");

    Doc d;
    d.set_str("name", "Alice");
    Doc& ins = users.insert(d);
    int id = ins.id();

    Doc *got = users.get(id);
    ASSERT_NOT_NULL(got, "get by id");
    ASSERT(strcmp(got->get_str("name"), "Alice") == 0, "correct doc");
    ASSERT(users.get(999) == nullptr, "get absent returns nullptr");
}

/* ---- Update ---- */

static void test_update(void)
{
    auto db = Database::memory();
    auto& users = db->collection("users");

    Doc d;
    d.set_str("name", "Alice");
    d.set_int("age", 25);
    Doc& ins = users.insert(d);

    Doc q;
    q.set_str("name", "Alice");
    Doc data;
    data.set_int("age", 26);

    int n = users.update(q, data);
    ASSERT_EQ(n, 1, "updated 1");
    ASSERT_EQ((int)users.get(ins.id())->get_int("age"), 26, "age is 26");
}

static void test_update_by_id(void)
{
    auto db = Database::memory();
    auto& users = db->collection("users");

    Doc d;
    d.set_str("name", "Alice");
    d.set_int("age", 25);
    Doc& ins = users.insert(d);

    Doc data;
    data.set_int("age", 30);
    int ok = users.update_by_id(ins.id(), data);
    ASSERT_EQ(ok, 1, "updated");
    ASSERT_EQ((int)users.get(ins.id())->get_int("age"), 30, "age=30");
}

/* ---- Delete ---- */

static void test_delete(void)
{
    auto db = Database::memory();
    auto& users = db->collection("users");

    Doc d;
    d.set_str("name", "Alice");
    users.insert(d);

    d = Doc();
    d.set_str("name", "Bob");
    users.insert(d);

    Doc q;
    q.set_str("name", "Alice");
    int n = users.remove(q);
    ASSERT_EQ(n, 1, "deleted 1");
    ASSERT_EQ(users.count(), 1, "1 remaining");
}

static void test_delete_by_id(void)
{
    auto db = Database::memory();
    auto& users = db->collection("users");

    Doc d;
    d.set_str("name", "Alice");
    Doc& ins = users.insert(d);

    int ok = users.remove_by_id(ins.id());
    ASSERT_EQ(ok, 1, "deleted");
    ASSERT_EQ(users.count(), 0, "empty");
}

static void test_clear(void)
{
    auto db = Database::memory();
    auto& users = db->collection("users");

    Doc d; d.set_str("name", "A"); users.insert(d);
    d = Doc(); d.set_str("name", "B"); users.insert(d);

    users.clear();
    ASSERT_EQ(users.count(), 0, "cleared");
}

static void test_drop(void)
{
    auto db = Database::memory();
    db->collection("users");
    ASSERT_EQ(db->collection_count(), 1, "1 collection");
    db->drop("users");
    ASSERT_EQ(db->collection_count(), 0, "0 collections");
}

/* ---- Simple comparisons (item: comparateurs) ---- */

static void test_comparators(void)
{
    using namespace utinydb;

    auto db = Database::memory();
    auto& scores = db->collection("scores");
    Doc d1; d1.set_str("who", "a"); d1.set_int("score", 5);
    Doc d2; d2.set_str("who", "b"); d2.set_dbl("score", 7.5);
    Doc d3; d3.set_str("who", "c"); d3.set_int("score", 12);
    Doc d4; d4.set_str("who", "d");           /* no score field */
    Doc d5; d5.set_str("who", "e"); d5.set_str("score", "high");
    Doc d6; d6.set_str("who", "f"); d6.set_bool("score", true);
    scores.insert(d1); scores.insert(d2); scores.insert(d3);
    scores.insert(d4); scores.insert(d5); scores.insert(d6);

    /* numeric ops match Int AND Double, ignore missing / wrong types */
    ASSERT_EQ((int)scores.find_gt("score", 7.5).size(), 1, "gt 7.5 -> only 12");
    ASSERT_EQ((int)scores.find_gt("score", 5).size(), 2, "gt 5 -> 7.5 and 12");
    ASSERT_EQ((int)scores.find_gte("score", 7.5).size(), 2, "gte 7.5");
    ASSERT_EQ((int)scores.find_lt("score", 6).size(), 1, "lt 6 -> only 5");
    ASSERT_EQ((int)scores.find_lte("score", 7.5).size(), 2, "lte 7.5");
    ASSERT_EQ((int)scores.find_gt("score", 100).size(), 0, "gt 100 -> none");

    /* string contains */
    Doc q; q.set_str("name", "hello world");
    auto& strings = db->collection("strings");
    strings.insert(q);
    ASSERT_EQ((int)strings.find_contains("name", "lo wo").size(), 1, "contains hit");
    ASSERT_EQ((int)strings.find_contains("name", "zzz").size(), 0, "contains miss");

    /* find_has: field present regardless of type */
    ASSERT_EQ((int)scores.find_has("score").size(), 5, "has score (5 with field)");
    ASSERT_EQ((int)scores.find_has("missing").size(), 0, "has missing");

    /* const overloads */
    const Collection& cscores = *db->find_collection("scores");
    ASSERT_EQ((int)cscores.find_gt("score", 7.5).size(), 1, "const find_gt");
    ASSERT_EQ((int)cscores.find_has("score").size(), 5, "const find_has");
}

/* ---- find with sort / limit / offset (item: tri et limite) ---- */

static void test_find_options(void)
{
    using namespace utinydb;

    auto db = Database::memory();
    auto& items = db->collection("items");
    for (int i = 0; i < 10; i++) {
        Doc d;
        d.set_str("name", "n" + std::to_string(i));
        d.set_int("rank", 9 - i);   /* reversed order on purpose */
        items.insert(d);
    }

    /* sort ascending by rank */
    FindOptions opts;
    opts.sort_by = "rank";
    auto all = items.find(Doc(), opts);
    ASSERT_EQ((int)all.size(), 10, "sort keeps all");
    int prev = -1;
    bool sorted = true;
    for (auto *d : all) {
        if (d->get_int("rank") < prev) sorted = false;
        prev = d->get_int("rank");
    }
    ASSERT(sorted, "ascending order");

    /* sort descending + limit */
    opts.sort_desc = true;
    opts.limit = 3;
    auto top3 = items.find(Doc(), opts);
    ASSERT_EQ((int)top3.size(), 3, "limit applied");
    ASSERT_EQ(top3[0]->get_int("rank"), 9, "desc first is max rank");
    ASSERT_EQ(top3[2]->get_int("rank"), 7, "desc third");

    /* offset + limit */
    FindOptions o2;
    o2.sort_by = "rank";          /* ascending: 0..9 */
    o2.offset = 2;
    o2.limit = 4;
    auto page = items.find(Doc(), o2);
    ASSERT_EQ((int)page.size(), 4, "page size");
    ASSERT_EQ(page[0]->get_int("rank"), 2, "offset skipped 2");

    /* no sort = insertion order preserved */
    FindOptions o3;
    o3.limit = 2;
    auto first2 = items.find(Doc(), o3);
    ASSERT(first2[0]->get_str("name") && std::string(first2[0]->get_str("name")) == "n0",
           "insertion order");
    ASSERT(first2[1]->get_str("name") && std::string(first2[1]->get_str("name")) == "n1",
           "insertion order 2");

    /* empty result when offset beyond end */
    FindOptions o4;
    o4.offset = 100;
    ASSERT_EQ((int)items.find(Doc(), o4).size(), 0, "offset beyond end");

    /* const overload */
    const Collection& citems = *db->find_collection("items");
    FindOptions o5;
    o5.sort_by = "rank";
    o5.limit = 1;
    auto ctop = citems.find(Doc(), o5);
    ASSERT_EQ((int)ctop.size(), 1, "const find + opts");
    ASSERT_EQ(ctop[0]->get_int("rank"), 0, "const sort asc first");
}
