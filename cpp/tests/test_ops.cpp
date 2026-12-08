/*
 * test_ops.cpp — atomic update operations (python operations.py parity).
 */

static void test_ops_increment_decrement(void)
{
    auto db = Database::memory();
    auto &c = db->collection("t");
    Doc d;
    d.set_str("name", "x");
    c.insert(d);

    Doc q;                            /* empty query = match all */
    std::vector<Op> ops = {
            Op::increment("age", 1),
            Op::increment("score", 2.5),
    };
    ASSERT_EQ(c.update_ops(q, ops), 1, "two docs updated");
    Doc *got = c.get(1);
    ASSERT_EQ((int)got->get_int("age"), 1, "missing increments from 0");
    ASSERT(got->get_type("score") == ValType::Double,
           "float amount -> double");

    ops = {Op::increment("age", 4), Op::decrement("age", 2)};
    ASSERT_EQ(c.update_ops(q, ops), 1, "update 2");
    ASSERT_EQ((int)got->get_int("age"), 3, "1+4-2 = 3, still int");
}

static void test_ops_set_unset(void)
{
    auto db = Database::memory();
    auto &c = db->collection("t");
    Doc d;
    d.set_int("n", 1);
    c.insert(d);

    Doc q;
    std::vector<Op> ops = {Op::set("role", std::string("admin")),
                           Op::unset("n")};
    ASSERT_EQ(c.update_ops(q, ops), 1, "set+unset");
    Doc *got = c.get(1);
    ASSERT(std::string(got->get_str("role")) == "admin", "set applied");
    ASSERT(!got->has("n"), "unset removed");

    /* nested set */
    Doc obj;
    obj.set_int("k", 7);
    ops = {Op::set("meta", std::make_shared<Doc>(obj))};
    ASSERT_EQ(c.update_ops(q, ops), 1, "set nested");
    ASSERT_EQ((int)got->get_object("meta")->get_int("k"), 7,
              "nested payload stored");
}

static void test_ops_push_pull_add(void)
{
    auto db = Database::memory();
    auto &c = db->collection("t");
    Doc d;
    d.set_int("n", 1);
    c.insert(d);
    Doc q;

    /* push on missing field creates the list */
    std::vector<Op> ops = {Op::push("tags", std::string("a"))};
    ASSERT_EQ(c.update_ops(q, ops), 1, "push create");
    Doc *got = c.get(1);
    ASSERT(got->get_type("tags") == ValType::Array, "array created");

    c.update_ops(q, {Op::push("tags", std::string("b"))});
    c.update_ops(q, {Op::push("tags", std::string("a"))});  /* dup ok */
    auto arr = got->get_array("tags");
    (void)0;
    ASSERT_EQ((int)arr->items.size(), 3, "push appends dup");

    /* add_to_set dedups — re-fetch: each commit replaces the array */
    c.update_ops(q, {Op::addToSet("tags", std::string("b"))});
    arr = got->get_array("tags");
    ASSERT_EQ((int)arr->items.size(), 3, "add_to_set skips existing");
    c.update_ops(q, {Op::addToSet("tags", std::string("c"))});
    arr = got->get_array("tags");
    ASSERT_EQ((int)arr->items.size(), 4, "add_to_set appends new");

    /* pull removes ALL equals, keeps order */
    c.update_ops(q, {Op::pull("tags", std::string("a"))});
    arr = got->get_array("tags");
    ASSERT_EQ((int)arr->items.size(), 2, "pull removed both a");
    ASSERT(std::get<std::string>(arr->items[0]) == "b", "order (0)");
    ASSERT(std::get<std::string>(arr->items[1]) == "c", "order (1)");
}

static void test_ops_min_max_toggle(void)
{
    auto db = Database::memory();
    auto &c = db->collection("t");
    Doc d;
    d.set_int("n", 10);
    d.set_bool("flag", true);
    c.insert(d);
    Doc q;

    c.update_ops(q, {Op::min("n", int64_t(5))});
    Doc *got = c.get(1);
    ASSERT_EQ((int)got->get_int("n"), 5, "min replaces greater");

    c.update_ops(q, {Op::min("n", int64_t(7))});
    ASSERT_EQ((int)got->get_int("n"), 5, "min keeps smaller");

    c.update_ops(q, {Op::max("n", int64_t(8))});
    ASSERT_EQ((int)got->get_int("n"), 8, "max replaces smaller");

    c.update_ops(q, {Op::max("missing", int64_t(3))});
    ASSERT_EQ((int)got->get_int("missing"), 3, "max fills missing");

    c.update_ops(q, {Op::toggle("flag")});
    ASSERT(!got->get_bool("flag"), "toggle flips true->false");
    c.update_ops(q, {Op::toggle("flag")});
    ASSERT(got->get_bool("flag"), "toggle flips back");
    c.update_ops(q, {Op::toggle("fresh")});
    ASSERT(got->get_bool("fresh"), "missing toggles to true");
}

static void test_ops_timestamp_rename_remove(void)
{
    auto db = Database::memory();
    auto &c = db->collection("t");
    Doc d;
    d.set_int("old", 42);
    d.set_int("gone", 1);
    c.insert(d);
    Doc q;

    std::vector<Op> ops = {
            Op::currentTimestamp("seen_at"),
            Op::renameField("old", "renamed"),
            Op::removeField("gone"),
    };
    ASSERT_EQ(c.update_ops(q, ops), 1, "three ops");
    Doc *got = c.get(1);

    std::string ts = got->get_str("seen_at") ? got->get_str("seen_at")
                                             : std::string();
    ASSERT(ts.size() >= 19 && ts.find('T') != std::string::npos,
           "ISO-8601 shape");
    ASSERT_EQ((int)got->get_int("renamed"), 42, "rename moved value");
    ASSERT(!got->has("old"), "old name gone");
    ASSERT(!got->has("gone"), "removed field gone");
}

static void test_ops_id_immutable(void)
{
    auto db = Database::memory();
    auto &c = db->collection("t");
    Doc d;
    d.set_int("n", 1);
    c.insert(d);
    Doc q;

    auto expect_throw = [&](const std::vector<Op> &ops,
                            const char *msg) {
        bool threw = false;
        try {
            c.update_ops(q, ops);
        } catch (const ConstraintError &) {
            threw = true;
        }
        ASSERT(threw, msg);
    };

    expect_throw({Op::set("_id", int64_t(99))}, "set _id rejected");
    ASSERT_EQ((int)c.get(1)->get_int("n"), 1, "doc untouched");

    expect_throw({Op::increment("_id", 1)}, "inc _id rejected");
    expect_throw({Op::renameField("_id", "id2")},
                 "rename _id rejected");
    ASSERT_EQ(c.get(1)->id(), 1, "id still 1");

    /* whole payload rejected before ANY op runs */
    expect_throw({Op::set("role", std::string("admin")),
                  Op::unset("_id")},
                 "mixed payload rejected");
    ASSERT(!c.get(1)->has("role"), "first op not applied");
}

static void test_ops_update_by_id(void)
{
    auto db = Database::memory();
    auto &c = db->collection("t");
    Doc d;
    d.set_int("n", 1);
    c.insert(d);

    ASSERT(c.update_by_id_ops(1, {Op::increment("n", 10)}),
           "by id ok");
    ASSERT_EQ((int)c.get(1)->get_int("n"), 11, "applied");
    ASSERT(!c.update_by_id_ops(42, {Op::increment("n", 10)}),
           "missing id");
}
