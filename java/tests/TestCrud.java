import utinydb.Collection;
import utinydb.Database;
import utinydb.Doc;
import utinydb.FindOptions;

import java.util.ArrayList;
import java.util.List;

/** CRUD, comparisons and sort/limit tests. */
public final class TestCrud {

    static void testInsertSimple() {
        Database db = Database.memory();
        Collection users = db.collection("users");
        Doc d = new Doc();
        d.setStr("name", "Alice");
        Doc inserted = users.insert(d);
        UTest.eq(users.count(), 1, "count after insert");
        UTest.eq(inserted.getId(), 1, "assigned id");
        UTest.eq(inserted.getInt("_id"), 1, "_id field set");
        UTest.eq(d.getId(), -1, "caller doc untouched");
    }

    static void testInsertAutoId() {
        Database db = Database.memory();
        Collection users = db.collection("users");
        Doc a = new Doc();
        a.setStr("name", "A");
        Doc b = new Doc();
        b.setStr("name", "B");
        Doc ia = users.insert(a);
        Doc ib = users.insert(b);
        UTest.eq(ia.getId(), 1, "first id 1");
        UTest.eq(ib.getId(), 2, "second id 2");
        UTest.eq(users.get(1).getInt("_id"), 1, "field _id 1");
        UTest.eq(users.get(2).getInt("_id"), 2, "field _id 2");
    }

    static void testInsertMany() {
        Database db = Database.memory();
        Collection users = db.collection("users");
        List<Doc> docs = new ArrayList<>();
        for (int i = 0; i < 3; i++) {
            Doc d = new Doc();
            d.setInt("i", i);
            docs.add(d);
        }
        // insert_many returns the created ids
        List<Long> ids = users.insertMany(docs);
        UTest.eq(ids.size(), 3, "inserted 3");
        UTest.eq(ids.get(0), 1, "first id is 1");
        UTest.eq(ids.get(2), 3, "third id is 3");
        UTest.eq(users.count(), 3, "count is 3");
    }

    static void testFindAll() {
        Database db = Database.memory();
        Collection users = db.collection("users");
        Doc d1 = new Doc();
        d1.setStr("name", "A");
        users.insert(d1);
        users.insert(new Doc());
        UTest.eq(users.findAll().size(), 2, "find_all");
        UTest.eq(users.count(), 2, "count");
    }

    static void testFindByField() {
        Database db = Database.memory();
        Collection users = db.collection("users");
        Doc a = new Doc();
        a.setStr("name", "Alice");
        Doc b = new Doc();
        b.setStr("name", "Bob");
        users.insert(a);
        users.insert(b);

        Doc q = new Doc();
        q.setStr("name", "Alice");
        List<Doc> found = users.find(q);
        UTest.eq(found.size(), 1, "one match");
        UTest.eqObj(found.get(0).getStr("name"), "Alice", "matched doc");

        Doc q2 = new Doc();
        q2.setStr("name", "Nobody");
        UTest.eq(users.find(q2).size(), 0, "no match");
        UTest.eq(users.find(new Doc()).size(), 2, "empty query matches all");
    }

    static void testFindOne() {
        Database db = Database.memory();
        Collection users = db.collection("users");
        Doc a = new Doc();
        a.setStr("name", "Alice");
        users.insert(a);
        Doc q = new Doc();
        q.setStr("name", "Alice");
        UTest.notNull(users.findOne(q), "findOne hit");
        Doc q2 = new Doc();
        q2.setStr("name", "Zed");
        UTest.isNull(users.findOne(q2), "findOne miss");
        UTest.check(users.exists(new Doc()), "exists with empty query");
    }

    static void testGetById() {
        Database db = Database.memory();
        Collection users = db.collection("users");
        Doc d = new Doc();
        d.setStr("name", "Alice");
        users.insert(d);
        UTest.notNull(users.get(1), "get existing");
        UTest.isNull(users.get(42), "get missing");
        UTest.check(users.existsId(1), "existsId existing");
        UTest.check(!users.existsId(42), "existsId missing");
        UTest.check(!users.existsId(-1), "existsId negative");
    }

    static void testUpdate() {
        Database db = Database.memory();
        Collection users = db.collection("users");
        Doc a = new Doc();
        a.setStr("name", "Alice");
        a.setInt("age", 30);
        users.insert(a);

        Doc q = new Doc();
        q.setStr("name", "Alice");
        Doc patch = new Doc();
        patch.setInt("age", 31);
        int n = users.update(q, patch);
        UTest.eq(n, 1, "one updated");
        UTest.eq(users.get(1).getInt("age"), 31, "value merged");
        UTest.eqObj(users.get(1).getStr("name"), "Alice", "other fields kept");

        Doc q2 = new Doc();
        q2.setStr("name", "Zed");
        UTest.eq(users.update(q2, patch), 0, "no match -> 0");
    }

    static void testUpdateById() {
        Database db = Database.memory();
        Collection users = db.collection("users");
        Doc a = new Doc();
        a.setStr("name", "Alice");
        users.insert(a);

        Doc patch = new Doc();
        patch.setStr("name", "Bob");
        UTest.check(users.updateById(1, patch), "updateById existing -> true");
        UTest.eqObj(users.get(1).getStr("name"), "Bob", "renamed");
        UTest.check(!users.updateById(99, patch), "updateById missing -> false");
    }

    static void testDelete() {
        Database db = Database.memory();
        Collection users = db.collection("users");
        for (int i = 0; i < 3; i++) {
            Doc d = new Doc();
            d.setInt("i", i);
            users.insert(d);
        }
        Doc q = new Doc();
        q.setInt("i", 0);
        UTest.eq(users.remove(q), 1, "remove one");
        UTest.eq(users.count(), 2, "two left");
        UTest.eq(users.remove(new Doc()), 2, "remove all (empty query)");
        UTest.eq(users.count(), 0, "empty now");
    }

    static void testDeleteById() {
        Database db = Database.memory();
        Collection users = db.collection("users");
        Doc d = new Doc();
        d.setStr("name", "Alice");
        users.insert(d);
        UTest.check(users.removeById(1), "removeById existing -> true");
        UTest.eq(users.count(), 0, "removed");
        UTest.check(!users.removeById(1), "removeById missing -> false");
        UTest.check(!users.removeById(42), "removeById other missing -> false");
    }

    static void testClear() {
        Database db = Database.memory();
        Collection users = db.collection("users");
        users.insert(new Doc());
        users.insert(new Doc());
        users.clear();
        UTest.eq(users.count(), 0, "cleared");
        users.clear();   // idempotent
        UTest.eq(users.count(), 0, "clear twice");
    }

    static void testDrop() {
        Database db = Database.memory();
        db.collection("users");
        UTest.eq(db.collectionCount(), 1, "one collection");
        db.drop("users");
        UTest.eq(db.collectionCount(), 0, "dropped");
        db.drop("nope");   // no-op, no throw
        UTest.eq(db.collectionCount(), 0, "drop missing is a no-op");
    }

    static void testComparators() {
        Database db = Database.memory();
        Collection scores = db.collection("scores");
        Doc d1 = new Doc();
        d1.setStr("who", "a");
        d1.setInt("score", 5);
        Doc d2 = new Doc();
        d2.setStr("who", "b");
        d2.setDbl("score", 7.5);
        Doc d3 = new Doc();
        d3.setStr("who", "c");
        d3.setInt("score", 12);
        Doc d4 = new Doc();
        d4.setStr("who", "d");               // no score field
        Doc d5 = new Doc();
        d5.setStr("who", "e");
        d5.setStr("score", "high");          // wrong type
        Doc d6 = new Doc();
        d6.setStr("who", "f");
        d6.setBool("score", true);           // bool is not numeric
        scores.insert(d1);
        scores.insert(d2);
        scores.insert(d3);
        scores.insert(d4);
        scores.insert(d5);
        scores.insert(d6);

        // numeric ops match int AND double, ignore missing / wrong types
        UTest.eq(scores.findGt("score", 7.5).size(), 1, "gt 7.5 -> only 12");
        UTest.eq(scores.findGt("score", 5).size(), 2, "gt 5 -> 7.5 and 12");
        UTest.eq(scores.findGte("score", 7.5).size(), 2, "gte 7.5");
        UTest.eq(scores.findLt("score", 6).size(), 1, "lt 6 -> only 5");
        UTest.eq(scores.findLte("score", 7.5).size(), 2, "lte 7.5");
        UTest.eq(scores.findGt("score", 100).size(), 0, "gt 100 -> none");

        // string contains
        Collection strings = db.collection("strings");
        Doc q = new Doc();
        q.setStr("name", "hello world");
        strings.insert(q);
        UTest.eq(strings.findContains("name", "lo wo").size(), 1, "contains hit");
        UTest.eq(strings.findContains("name", "zzz").size(), 0, "contains miss");

        // findHas: field present regardless of type
        UTest.eq(scores.findHas("score").size(), 5, "has score (5 with field)");
        UTest.eq(scores.findHas("missing").size(), 0, "has missing");
    }

    static void testFindOptions() {
        Database db = Database.memory();
        Collection items = db.collection("items");
        for (int i = 0; i < 10; i++) {
            Doc d = new Doc();
            d.setStr("name", "n" + i);
            d.setInt("rank", 9 - i);   // reversed order on purpose
            items.insert(d);
        }

        // sort ascending by rank
        FindOptions opts = new FindOptions().sortBy("rank");
        List<Doc> all = items.find(new Doc(), opts);
        UTest.eq(all.size(), 10, "sort keeps all");
        int prev = -1;
        boolean sorted = true;
        for (Doc d : all) {
            if (d.getInt("rank") < prev) sorted = false;
            prev = (int) d.getInt("rank");
        }
        UTest.check(sorted, "ascending order");

        // sort descending + limit
        FindOptions o1 = new FindOptions().sortBy("rank").sortDesc(true).limit(3);
        List<Doc> top3 = items.find(new Doc(), o1);
        UTest.eq(top3.size(), 3, "limit applied");
        UTest.eq(top3.get(0).getInt("rank"), 9, "desc first is max rank");
        UTest.eq(top3.get(2).getInt("rank"), 7, "desc third");

        // offset + limit
        FindOptions o2 = new FindOptions().sortBy("rank").offset(2).limit(4);
        List<Doc> page = items.find(new Doc(), o2);
        UTest.eq(page.size(), 4, "page size");
        UTest.eq(page.get(0).getInt("rank"), 2, "offset skipped 2");

        // no sort = insertion order preserved
        FindOptions o3 = new FindOptions().limit(2);
        List<Doc> first2 = items.find(new Doc(), o3);
        UTest.eqObj(first2.get(0).getStr("name"), "n0", "insertion order");
        UTest.eqObj(first2.get(1).getStr("name"), "n1", "insertion order 2");

        // offset beyond end
        FindOptions o4 = new FindOptions().offset(100);
        UTest.eq(items.find(new Doc(), o4).size(), 0, "offset beyond end");

        // deterministic tiebreak on equal sort keys (by _id)
        Collection dupes = db.collection("dupes");
        for (int i = 0; i < 3; i++) {
            Doc d = new Doc();
            d.setInt("k", 1);
            dupes.insert(d);
        }
        FindOptions o5 = new FindOptions().sortBy("k");
        List<Doc> tied = dupes.find(new Doc(), o5);
        UTest.eq(tied.get(0).getId(), 1, "tiebreak first _id");
        UTest.eq(tied.get(1).getId(), 2, "tiebreak second _id");
        UTest.eq(tied.get(2).getId(), 3, "tiebreak third _id");
    }
}
