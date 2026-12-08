/*
 * test_agg.cpp — upsert / distinct / group_by / aliases (feature parity
 * with the Python reference).
 */

static void test_upsert(void)
{
    auto db = Database::memory();
    auto &c = db->collection("t");

    Doc q;
    q.set_str("name", "Alice");
    Doc data;
    data.set_str("name", "Alice");
    data.set_int("age", 30);

    Doc *d1 = c.upsert(q, data);
    ASSERT(d1 != nullptr, "upsert inserts when no match");
    ASSERT_EQ(c.count(), 1, "one doc");
    ASSERT_EQ(static_cast<int>(d1->get_int("age")), 30, "inserted payload");

    data.set_int("age", 31);
    Doc *d2 = c.upsert(q, data);
    ASSERT(d2 != nullptr, "upsert finds match");
    ASSERT_EQ(c.count(), 1, "no duplicate created");
    ASSERT_EQ(d1->id(), d2->id(), "same id");
    ASSERT_EQ(static_cast<int>(d2->get_int("age")), 31, "payload applied");
    ASSERT(std::string(d2->get_str("name")) == "Alice", "name kept");
}

static void test_distinct(void)
{
    auto db = Database::memory();
    auto &c = db->collection("t");
    const char *roles[] = {"admin", "user", "admin", "user", "guest"};
    for (int i = 0; i < 5; i++) {
        Doc d;
        d.set_str("role", roles[i]);
        c.insert(d);
    }
    Doc extra;
    extra.set_int("age", 9);
    c.insert(extra);

    auto v = c.distinct("role");
    ASSERT_EQ(static_cast<int>(v.size()), 3, "three distinct roles");
    ASSERT(std::get<std::string>(v[0]) == "admin", "order (1)");
    ASSERT(std::get<std::string>(v[1]) == "user", "order (2)");
    ASSERT(std::get<std::string>(v[2]) == "guest", "order (3)");

    Doc q;
    q.set_str("role", "admin");
    auto v2 = c.distinct("role", &q);
    ASSERT_EQ(static_cast<int>(v2.size()), 1, "filtered distinct");
}

static void test_group_by(void)
{
    auto db = Database::memory();
    auto &c = db->collection("t");
    struct Row { const char *dept; int64_t salary; };
    const Row rows[] = {{"eng", 100}, {"eng", 200}, {"sales", 50},
                        {"eng", 300}};
    for (const auto &r : rows) {
        Doc d;
        d.set_str("dept", r.dept);
        d.set_int("salary", r.salary);
        c.insert(d);
    }

    Collection::GroupOpts o;
    o.with_count = true;
    o.avg_field = "salary";
    o.sum_field = "salary";
    o.min_field = "salary";
    o.max_field = "salary";
    auto g = c.group_by("dept", nullptr, o);
    ASSERT_EQ(static_cast<int>(g.size()), 2, "two groups");

    const Doc &eng = *g[0];
    ASSERT(std::string(eng.get_str("dept")) == "eng", "eng first");
    ASSERT_EQ(static_cast<int>(eng.get_int("count")), 3, "eng count");
    ASSERT_EQ(static_cast<int>(eng.get_int("sum_salary")), 600,
              "sum stays int");
    ASSERT_EQ(static_cast<int>(eng.get_int("min_salary")), 100, "min");
    ASSERT_EQ(static_cast<int>(eng.get_int("max_salary")), 300, "max");
    ASSERT(eng.get_dbl("avg_salary") == 200.0, "avg");

    const Doc &sales = *g[1];
    ASSERT(std::string(sales.get_str("dept")) == "sales", "sales 2nd");
    ASSERT_EQ(static_cast<int>(sales.get_int("count")), 1, "sales count");

    /* no opts -> key-only rows */
    auto g2 = c.group_by("dept");
    ASSERT_EQ(static_cast<int>(g2.size()), 2, "key-only groups");
    ASSERT_EQ(g2[0]->field_count(), 1, "single field row");

    Doc q;
    q.set_str("dept", "sales");
    auto g3 = c.group_by("dept", &q, o);
    ASSERT_EQ(static_cast<int>(g3.size()), 1, "filtered group");
}

static void test_aliases(void)
{
    auto db = Database::memory();
    auto &c = db->collection("t");
    for (int i = 0; i < 3; i++) {
        Doc d;
        d.set_int("n", i);
        c.insert(d);
    }

    Doc q;
    q.set_int("n", 1);
    auto r = c.search(q);
    ASSERT_EQ(static_cast<int>(r.size()), 1, "search matches");

    auto list = c.to_list();
    ASSERT_EQ(static_cast<int>(list.size()), 3, "to_list size");
    list[0].set_int("n", 99);
    ASSERT_EQ(static_cast<int>(c.get(1)->get_int("n")), 0,
              "original untouched (clone)");

    Doc a;
    a.set_int("n", 7);
    Doc b;
    b.set_int("n", 8);
    auto ids = c.from_list({a, b});
    ASSERT_EQ(static_cast<int>(ids.size()), 2, "from_list inserts");
    ASSERT_EQ(c.count(), 5, "count after from_list");

    ASSERT_EQ(c.truncate(), 1, "truncate removes");
    ASSERT_EQ(c.count(), 0, "empty after truncate");
    ASSERT_EQ(c.truncate(), 0, "truncate on empty = 0");
}
