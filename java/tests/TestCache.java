/**
 * TestCache — query result cache (python QueryCache parity).
 *
 * Java find() returns live Doc handles, so cache entries borrow
 * those references — invalidation on every mutation guarantees a
 * hit is always exactly what a fresh find would return.
 */
import utinydb.Collection;
import utinydb.Database;
import utinydb.Doc;
import utinydb.FindOptions;
import utinydb.QueryCache;

import java.util.List;

public final class TestCache {

    private TestCache() {
    }

    private static Doc qInt(String field, long v) {
        Doc d = new Doc();
        d.setInt(field, v);
        return d;
    }

    public static void testCacheHit() {
        Database db = Database.memory();
        QueryCache cache = db.enableQueryCache(4);
        Collection users = db.collection("users");
        Doc a = new Doc();
        a.setStr("name", "Alice");
        a.setInt("age", 30);
        users.insert(a);
        Doc b = new Doc();
        b.setStr("name", "Bob");
        b.setInt("age", 20);
        users.insert(b);

        Doc cond = qInt("age", 30);
        long hits0 = cache.hits();
        long misses0 = cache.misses();

        List<Doc> r1 = users.find(cond);
        UTest.eq(cache.misses(), misses0 + 1, "miss #1");
        List<Doc> r2 = users.find(cond);
        UTest.eq(cache.hits(), hits0 + 1, "hit #1");
        UTest.eq(r1.size(), 1, "1 result");
        UTest.eq(r2.size(), 1, "1 result (hit)");
        UTest.check(r1.get(0) == r2.get(0),
                "hit returns the same live doc");
    }

    public static void testInvalidation() {
        Database db = Database.memory();
        db.enableQueryCache(8);
        Collection users = db.collection("users");
        Doc seed = new Doc();
        seed.setStr("name", "Alice");
        seed.setInt("age", 30);
        users.insert(seed);

        Doc cond = qInt("age", 30);

        /* insert invalidates */
        List<Doc> r = users.find(cond);
        UTest.eq(r.size(), 1, "1 before insert");
        Doc eve = new Doc();
        eve.setStr("name", "Eve");
        eve.setInt("age", 30);
        users.insert(eve);
        r = users.find(cond);
        UTest.eq(r.size(), 2, "insert invalidated (2 now)");

        /* update invalidates */
        Doc q = new Doc();
        q.setStr("name", "Alice");
        Doc patch = new Doc();
        patch.setInt("age", 20);
        users.update(q, patch);
        Doc c30 = qInt("age", 30);
        r = users.find(c30);
        UTest.eq(r.size(), 1, "update invalidated (Eve only)");
        Doc c20 = qInt("age", 20);
        r = users.find(c20);
        UTest.eq(r.size(), 1, "Alice now 20");

        /* delete invalidates */
        Doc dq = new Doc();
        dq.setStr("name", "Eve");
        UTest.eq(users.remove(dq), 1, "deleted Eve");
        r = users.find(cond);
        UTest.eq(r.size(), 0, "delete invalidated (none left)");

        /* clear invalidates */
        r = users.find(c20);
        UTest.eq(r.size(), 1, "Alice still 20");
        users.clear();
        r = users.find(c20);
        UTest.eq(r.size(), 0, "clear invalidated");
    }

    public static void testInvalidationScoped() {
        Database db = Database.memory();
        db.enableQueryCache(8);
        Collection posts = db.collection("posts");
        Collection users = db.collection("users");
        Doc p = new Doc();
        p.setInt("age", 30);
        posts.insert(p);

        Doc cond = qInt("age", 30);
        posts.find(cond);                    // miss -> cached
        long hits0 = db.queryCache().hits();
        posts.find(cond);
        UTest.eq(db.queryCache().hits(), hits0 + 1, "posts hit");

        /* mutate users — posts cache must survive */
        Doc u = new Doc();
        u.setInt("age", 99);
        users.insert(u);
        posts.find(cond);
        UTest.eq(db.queryCache().hits(), hits0 + 2,
                "posts cache untouched by users mutation");
    }

    public static void testDisableEnable() {
        Database db = Database.memory();
        QueryCache cache = db.enableQueryCache(8);
        Collection users = db.collection("users");
        Doc seed = new Doc();
        seed.setInt("age", 30);
        users.insert(seed);

        db.disableQueryCache();
        UTest.check(!cache.enabled, "disabled");
        Doc cond = qInt("age", 30);
        users.find(cond);
        long hits = cache.hits();
        users.find(cond);
        UTest.eq(cache.hits(), hits, "no new hits while disabled");

        db.enableQueryCache();
        users.find(cond);                    // repopulates (miss)
        users.find(cond);                    // now a hit
        UTest.eq(cache.hits(), hits + 1, "hit after re-enable");
    }

    public static void testSizeBound() {
        Database db = Database.memory();
        QueryCache cache = db.enableQueryCache(2);
        Collection c = db.collection("c");
        for (long i = 0; i < 10; i++) {
            Doc d = new Doc();
            d.setInt("v", i);
            c.insert(d);
        }
        for (long i = 0; i < 10; i++) {
            c.find(qInt("v", i));
        }
        UTest.check(cache.size() <= 2, "bounded by max_size");

        /* size < 1 rejected when CREATED (python ValueError;
         * re-enabling an existing cache only flips `enabled`) */
        Database db2 = Database.memory();
        boolean threw = false;
        try {
            db2.enableQueryCache(0);
        } catch (IllegalArgumentException e) {
            threw = true;
        }
        UTest.check(threw, "size < 1 rejected");
    }

    public static void testOptionsPartOfKey() {
        Database db = Database.memory();
        db.enableQueryCache(8);
        Collection users = db.collection("users");
        Doc a = new Doc();
        a.setInt("age", 30);
        users.insert(a);
        Doc b = new Doc();
        b.setInt("age", 30);
        users.insert(b);

        Doc cond = qInt("age", 30);
        FindOptions o1 = new FindOptions().limit(1);
        FindOptions o2 = new FindOptions().limit(5);
        List<Doc> r1 = users.find(cond, o1);
        List<Doc> r2 = users.find(cond, o2);
        UTest.eq(r1.size(), 1, "limit 1");
        UTest.eq(r2.size(), 2, "limit 5");
        UTest.check(db.queryCache().size() >= 2,
                "options in the key");

        List<Doc> r3 = users.find(cond, o1);
        UTest.eq(r3.size(), 1, "cached limit=1 hit");
    }

    public static void testFindAllNotCached() {
        Database db = Database.memory();
        QueryCache cache = db.enableQueryCache(8);
        Collection users = db.collection("users");
        Doc seed = new Doc();
        seed.setInt("age", 30);
        users.insert(seed);

        long misses0 = cache.misses();
        int size0 = cache.size();
        List<Doc> r1 = users.findAll();
        List<Doc> r2 = users.findAll();
        UTest.eq(r1.size(), 1, "1 result");
        UTest.eq(r2.size(), 1, "1 result");
        UTest.eq(cache.misses(), misses0,
                "findAll never counted (not cached)");
        UTest.eq(cache.size(), size0, "findAll never stored");
    }

    public static void testClearAndDrop() {
        Database db = Database.memory();
        QueryCache cache = db.enableQueryCache(8);
        Collection users = db.collection("users");
        Doc seed = new Doc();
        seed.setInt("age", 30);
        users.insert(seed);

        Doc cond = qInt("age", 30);
        users.find(cond);
        UTest.eq(cache.size(), 1, "one entry");
        long hits = cache.hits();

        cache.clear();
        UTest.eq(cache.size(), 0, "cleared");
        UTest.eq(cache.hits(), hits, "counters untouched by clear");

        users.find(cond);
        UTest.eq(cache.size(), 1, "repopulated");

        db.drop("users");
        UTest.eq(cache.size(), 0, "drop invalidated");
    }
}
