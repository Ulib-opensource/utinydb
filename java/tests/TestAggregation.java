import utinydb.Collection;
import utinydb.Database;
import utinydb.Doc;

/** count / exists / min / max / avg / sum. */
public final class TestAggregation {

    private static Collection seeded() {
        Database db = Database.memory();
        Collection c = db.collection("nums");
        int[] vals = {5, 15, 10};
        for (int v : vals) {
            Doc d = new Doc();
            d.setInt("v", v);
            c.insert(d);
        }
        Doc f = new Doc();
        f.setDbl("v", 20.0);
        c.insert(f);   // doubles count too
        Doc x = new Doc();
        x.setStr("v", "nope");
        c.insert(x);   // wrong type ignored by aggregations
        return c;
    }

    static void testCount() {
        Collection c = seeded();
        UTest.eq(c.count(), 5, "count all docs");
    }

    static void testExists() {
        Collection c = seeded();
        Doc q = new Doc();
        q.setInt("v", 15);
        UTest.check(c.exists(q), "exists match");
        Doc q2 = new Doc();
        q2.setInt("v", 999);
        UTest.check(!c.exists(q2), "exists no match");
    }

    static void testMinMax() {
        Collection c = seeded();
        UTest.eq(c.minInt("v"), 5, "min int");
        UTest.eq(c.maxInt("v"), 20, "max includes double 20.0");
        UTest.eq(c.minInt("missing"), 0, "min missing -> 0");
        UTest.eq(c.maxInt("missing"), 0, "max missing -> 0");
    }

    static void testAvg() {
        Collection c = seeded();
        // 5 + 15 + 10 + 20 = 50 / 4 = 12.5 (string field skipped)
        UTest.eqD(c.avg("v"), 12.5, "avg numeric fields");
        UTest.eqD(c.avg("missing"), 0.0, "avg missing -> 0");
    }

    static void testSum() {
        Collection c = seeded();
        UTest.eq(c.sumInt("v"), 50, "sum numeric fields");
        UTest.eq(c.sumInt("missing"), 0, "sum missing -> 0");
    }
}
