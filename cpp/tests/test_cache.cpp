/*
 * test_cache.cpp — query result cache (python QueryCache parity).
 *
 * C++ find() returns live Doc* handles, so cache entries borrow
 * those pointers — invalidation on every mutation guarantees a hit
 * is always exactly what a fresh find would return.
 */

#include <stdexcept>

static Doc *q_int(const char *field, int64_t v)
{
    /* returns a heap cond the caller frees via unique_ptr */
    auto d = std::make_unique<Doc>();
    d->set_int(field, v);
    return d.release();
}

static void test_cache_hit(void)
{
    auto db = Database::memory();
    QueryCache &cache = db->enable_query_cache(4);
    auto& users = db->collection("users");
    Doc a;
    a.set_str("name", "Alice");
    a.set_int("age", 30);
    users.insert(a);
    Doc b;
    b.set_str("name", "Bob");
    b.set_int("age", 20);
    users.insert(b);

    std::unique_ptr<Doc> cond(q_int("age", 30));
    long hits0 = cache.hits();
    long misses0 = cache.misses();

    auto r1 = users.find(*cond);
    ASSERT_EQ(cache.misses(), misses0 + 1, "miss #1");
    auto r2 = users.find(*cond);
    ASSERT_EQ(cache.hits(), hits0 + 1, "hit #1");
    ASSERT_EQ((int)r1.size(), 1, "1 result");
    ASSERT_EQ((int)r2.size(), 1, "1 result (hit)");
    ASSERT(r1[0] == r2[0], "hit returns the same live doc");
}

static void test_invalidation(void)
{
    auto db = Database::memory();
    db->enable_query_cache(8);
    auto& users = db->collection("users");
    Doc seed;
    seed.set_str("name", "Alice");
    seed.set_int("age", 30);
    users.insert(seed);

    std::unique_ptr<Doc> cond(q_int("age", 30));

    /* insert invalidates */
    auto r = users.find(*cond);
    ASSERT_EQ((int)r.size(), 1, "1 before insert");
    Doc eve;
    eve.set_str("name", "Eve");
    eve.set_int("age", 30);
    users.insert(eve);
    r = users.find(*cond);
    ASSERT_EQ((int)r.size(), 2, "insert invalidated (2 now)");

    /* update invalidates */
    Doc q;
    q.set_str("name", "Alice");
    Doc patch;
    patch.set_int("age", 20);
    users.update(q, patch);
    std::unique_ptr<Doc> c30(q_int("age", 30));
    r = users.find(*c30);
    ASSERT_EQ((int)r.size(), 1, "update invalidated (Eve only)");
    std::unique_ptr<Doc> c20(q_int("age", 20));
    r = users.find(*c20);
    ASSERT_EQ((int)r.size(), 1, "Alice now 20");

    /* delete invalidates */
    Doc dq;
    dq.set_str("name", "Eve");
    ASSERT_EQ(users.remove(dq), 1, "deleted Eve");
    r = users.find(*cond);
    ASSERT_EQ((int)r.size(), 0, "delete invalidated (none left)");

    /* clear invalidates */
    r = users.find(*c20);
    ASSERT_EQ((int)r.size(), 1, "Alice still 20");
    users.clear();
    r = users.find(*c20);
    ASSERT_EQ((int)r.size(), 0, "clear invalidated");
}

static void test_invalidation_scoped(void)
{
    auto db = Database::memory();
    db->enable_query_cache(8);
    auto& posts = db->collection("posts");
    auto& users = db->collection("users");
    Doc p;
    p.set_int("age", 30);
    posts.insert(p);

    std::unique_ptr<Doc> cond(q_int("age", 30));
    auto rm = posts.find(*cond);           /* miss -> cached */
    long hits0 = db->query_cache()->hits();
    auto r = posts.find(*cond);
    ASSERT_EQ(db->query_cache()->hits(), hits0 + 1, "posts hit");

    /* mutate users — posts cache must survive */
    Doc u;
    u.set_int("age", 99);
    users.insert(u);
    r = posts.find(*cond);
    ASSERT_EQ(db->query_cache()->hits(), hits0 + 2,
              "posts cache untouched by users mutation");
}

static void test_disable_enable(void)
{
    auto db = Database::memory();
    QueryCache &cache = db->enable_query_cache(8);
    auto& users = db->collection("users");
    Doc seed;
    seed.set_int("age", 30);
    users.insert(seed);

    db->disable_query_cache();
    ASSERT(!cache.enabled, "disabled");
    std::unique_ptr<Doc> cond(q_int("age", 30));
    auto r = users.find(*cond);
    long hits = cache.hits();
    r = users.find(*cond);
    ASSERT_EQ(cache.hits(), hits, "no new hits while disabled");

    db->enable_query_cache();
    r = users.find(*cond);                 /* repopulates (miss) */
    r = users.find(*cond);                 /* now a hit */
    ASSERT_EQ(cache.hits(), hits + 1, "hit after re-enable");
}

static void test_size_bound(void)
{
    auto db = Database::memory();
    QueryCache &cache = db->enable_query_cache(2);
    auto& c = db->collection("c");
    for (int64_t i = 0; i < 10; i++) {
        Doc d;
        d.set_int("v", i);
        c.insert(d);
    }
    for (int64_t i = 0; i < 10; i++) {
        std::unique_ptr<Doc> cond(q_int("v", i));
        auto r = c.find(*cond);
    }
    ASSERT(cache.size() <= 2, "bounded by max_size");

    /* size < 1 is rejected when the cache is CREATED (python:
     * QueryCache(cache_size) raises at construction; re-enabling an
     * existing cache only flips `enabled`, as python does) */
    auto db2 = Database::memory();
    bool threw = false;
    try {
        db2->enable_query_cache(0);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    ASSERT(threw, "size < 1 rejected");
}

static void test_options_part_of_key(void)
{
    auto db = Database::memory();
    db->enable_query_cache(8);
    auto& users = db->collection("users");
    Doc a;
    a.set_int("age", 30);
    users.insert(a);
    Doc b;
    b.set_int("age", 30);
    users.insert(b);

    std::unique_ptr<Doc> cond(q_int("age", 30));
    FindOptions o1;
    o1.limit = 1;
    FindOptions o2;
    o2.limit = 5;
    auto r1 = users.find(*cond, o1);
    auto r2 = users.find(*cond, o2);
    ASSERT_EQ((int)r1.size(), 1, "limit 1");
    ASSERT_EQ((int)r2.size(), 2, "limit 5");
    /* different options -> separate entries (>= 2) */
    ASSERT(db->query_cache()->size() >= 2, "options in the key");

    /* a hit for limit=1 still respects the limit */
    auto r3 = users.find(*cond, o1);
    ASSERT_EQ((int)r3.size(), 1, "cached limit=1 hit");
}

static void test_find_all_not_cached(void)
{
    auto db = Database::memory();
    QueryCache &cache = db->enable_query_cache(8);
    auto& users = db->collection("users");
    Doc seed;
    seed.set_int("age", 30);
    users.insert(seed);

    long misses0 = cache.misses();
    size_t size0 = cache.size();
    auto r1 = users.find_all();
    auto r2 = users.find_all();
    ASSERT_EQ((int)r1.size(), 1, "1 result");
    ASSERT_EQ((int)r2.size(), 1, "1 result");
    ASSERT_EQ(cache.misses(), misses0,
              "find_all never counted (not cached)");
    ASSERT_EQ((int)cache.size(), (int)size0,
              "find_all never stored");
}

static void test_clear_and_drop(void)
{
    auto db = Database::memory();
    QueryCache &cache = db->enable_query_cache(8);
    auto& users = db->collection("users");
    Doc seed;
    seed.set_int("age", 30);
    users.insert(seed);

    std::unique_ptr<Doc> cond(q_int("age", 30));
    auto r = users.find(*cond);
    ASSERT_EQ((int)cache.size(), 1, "one entry");
    long hits = cache.hits();

    cache.clear();
    ASSERT_EQ((int)cache.size(), 0, "cleared");
    ASSERT_EQ(cache.hits(), hits, "counters untouched by clear");

    r = users.find(*cond);
    ASSERT_EQ((int)cache.size(), 1, "repopulated");

    /* drop invalidates that collection */
    db->drop("users");
    ASSERT_EQ((int)cache.size(), 0, "drop invalidated");
}
