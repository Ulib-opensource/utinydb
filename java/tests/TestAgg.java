import utinydb.Collection;
import utinydb.Database;
import utinydb.Doc;

import java.util.List;

/** upsert / distinct / group_by / aliases (feature parity). */
public final class TestAgg {
    private TestAgg() {
    }

    public static void testUpsert() {
        Database db = Database.memory();
        Collection c = db.collection("t");

        Doc q = new Doc();
        q.setStr("name", "Alice");
        Doc data = new Doc();
        data.setStr("name", "Alice");
        data.setInt("age", 30);

        Doc d1 = c.upsert(q, data);
        UTest.notNull(d1, "upsert inserts when no match");
        UTest.eq(c.count(), 1, "one doc");
        UTest.eq(d1.getInt("age"), 30, "inserted payload");

        data.setInt("age", 31);
        Doc d2 = c.upsert(q, data);
        UTest.notNull(d2, "upsert finds match");
        UTest.eq(c.count(), 1, "no duplicate created");
        UTest.eq(d1.getId(), d2.getId(), "same id");
        UTest.eq(d2.getInt("age"), 31, "payload applied");
        UTest.check("Alice".equals(d2.getStr("name")), "name kept");
    }

    public static void testDistinct() {
        Database db = Database.memory();
        Collection c = db.collection("t");
        String[] roles = {"admin", "user", "admin", "user", "guest"};
        for (String r : roles) {
            Doc d = new Doc();
            d.setStr("role", r);
            c.insert(d);
        }
        Doc extra = new Doc();
        extra.setInt("age", 9);
        c.insert(extra);

        List<Object> v = c.distinct("role");
        UTest.eq(v.size(), 3, "three distinct roles");
        UTest.check("admin".equals(v.get(0)), "order (1)");
        UTest.check("user".equals(v.get(1)), "order (2)");
        UTest.check("guest".equals(v.get(2)), "order (3)");

        Doc q = new Doc();
        q.setStr("role", "admin");
        UTest.eq(c.distinct("role", q).size(), 1, "filtered distinct");
    }

    public static void testGroupBy() {
        Database db = Database.memory();
        Collection c = db.collection("t");
        String[] depts = {"eng", "eng", "sales", "eng"};
        long[] salaries = {100, 200, 50, 300};
        for (int i = 0; i < depts.length; i++) {
            Doc d = new Doc();
            d.setStr("dept", depts[i]);
            d.setInt("salary", salaries[i]);
            c.insert(d);
        }

        Collection.GroupOpts o = new Collection.GroupOpts();
        o.withCount = true;
        o.avgField = "salary";
        o.sumField = "salary";
        o.minField = "salary";
        o.maxField = "salary";
        List<Doc> g = c.groupBy("dept", null, o);
        UTest.eq(g.size(), 2, "two groups");

        Doc eng = g.get(0);
        UTest.check("eng".equals(eng.getStr("dept")), "eng first");
        UTest.eq(eng.getInt("count"), 3, "eng count");
        UTest.eq(eng.getInt("sum_salary"), 600, "sum stays int");
        UTest.eq(eng.getInt("min_salary"), 100, "min");
        UTest.eq(eng.getInt("max_salary"), 300, "max");
        UTest.eqD(eng.getDbl("avg_salary"), 200.0, "avg");

        Doc sales = g.get(1);
        UTest.check("sales".equals(sales.getStr("dept")), "sales 2nd");
        UTest.eq(sales.getInt("count"), 1, "sales count");

        /* no opts -> key-only rows */
        List<Doc> g2 = c.groupBy("dept");
        UTest.eq(g2.size(), 2, "key-only groups");
        UTest.eq(g2.get(0).fieldCount(), 1, "single field row");

        Doc q = new Doc();
        q.setStr("dept", "sales");
        UTest.eq(c.groupBy("dept", q, o).size(), 1, "filtered group");
    }

    public static void testAliases() {
        Database db = Database.memory();
        Collection c = db.collection("t");
        for (int i = 0; i < 3; i++) {
            Doc d = new Doc();
            d.setInt("n", i);
            c.insert(d);
        }

        Doc q = new Doc();
        q.setInt("n", 1);
        UTest.eq(c.search(q).size(), 1, "search matches");

        List<Doc> list = c.toList();
        UTest.eq(list.size(), 3, "toList size");
        list.get(0).setInt("n", 99);
        UTest.eq(c.get(1).getInt("n"), 0, "original untouched (clone)");

        Doc a = new Doc();
        a.setInt("n", 7);
        Doc b = new Doc();
        b.setInt("n", 8);
        UTest.eq(c.fromList(List.of(a, b)).size(), 2, "fromList inserts");
        UTest.eq(c.count(), 5, "count after fromList");

        UTest.eq(c.truncate(), 1, "truncate removes");
        UTest.eq(c.count(), 0, "empty after truncate");
        UTest.eq(c.truncate(), 0, "truncate on empty = 0");
    }
}
