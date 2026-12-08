import utinydb.Collection;
import utinydb.ConstraintException;
import utinydb.Database;
import utinydb.Doc;
import utinydb.Op;
import utinydb.ValType;

import java.util.List;

/** Atomic update operations (python operations.py parity). */
public final class TestOps {
    private TestOps() {
    }

    public static void testOpsIncrementDecrement() {
        Database db = Database.memory();
        Collection c = db.collection("t");
        Doc d = new Doc();
        d.setStr("name", "x");
        c.insert(d);

        Doc q = new Doc();
        c.updateOps(q, List.of(Op.increment("age", 1),
                Op.increment("score", 2.5)));
        Doc got = c.get(1);
        UTest.eq(got.getInt("age"), 1, "missing increments from 0");
        UTest.check(got.getType("score") == ValType.DOUBLE,
                "float amount -> double");

        c.updateOps(q, List.of(Op.increment("age", 4),
                Op.decrement("age", 2)));
        UTest.eq(got.getInt("age"), 3, "1+4-2 = 3, still int");
    }

    public static void testOpsSetUnset() {
        Database db = Database.memory();
        Collection c = db.collection("t");
        Doc d = new Doc();
        d.setInt("n", 1);
        c.insert(d);

        Doc q = new Doc();
        c.updateOps(q, List.of(Op.set("role", "admin"), Op.unset("n")));
        Doc got = c.get(1);
        UTest.check("admin".equals(got.getStr("role")), "set applied");
        UTest.check(!got.has("n"), "unset removed");

        Doc obj = new Doc();
        obj.setInt("k", 7);
        c.updateOps(q, List.of(Op.set("meta", obj)));
        UTest.check(got.getType("meta") == ValType.OBJECT,
                "nested payload stored");
        UTest.eqObj(((java.util.Map<?, ?>) got.fields().get("meta"))
                .get("k"), 7L, "nested value");
    }

    public static void testOpsPushPullAdd() {
        Database db = Database.memory();
        Collection c = db.collection("t");
        Doc d = new Doc();
        d.setInt("n", 1);
        c.insert(d);
        Doc q = new Doc();

        c.updateOps(q, List.of(Op.push("tags", "a")));
        Doc got = c.get(1);
        UTest.check(got.getType("tags") == ValType.ARRAY,
                "array created");

        c.updateOps(q, List.of(Op.push("tags", "b")));
        c.updateOps(q, List.of(Op.push("tags", "a")));   /* dup ok */
        java.util.List<?> arr =
                (java.util.List<?>) got.fields().get("tags");
        UTest.eq(arr.size(), 3, "push appends dup");

        c.updateOps(q, List.of(Op.addToSet("tags", "b")));
        arr = (java.util.List<?>) got.fields().get("tags");
        UTest.eq(arr.size(), 3, "add_to_set skips existing");
        c.updateOps(q, List.of(Op.addToSet("tags", "c")));
        arr = (java.util.List<?>) got.fields().get("tags");
        UTest.eq(arr.size(), 4, "add_to_set appends new");

        c.updateOps(q, List.of(Op.pull("tags", "a")));
        arr = (java.util.List<?>) got.fields().get("tags");
        UTest.eq(arr.size(), 2, "pull removed both a");
        UTest.eqObj(arr.get(0), "b", "order (0)");
        UTest.eqObj(arr.get(1), "c", "order (1)");
    }

    public static void testOpsMinMaxToggle() {
        Database db = Database.memory();
        Collection c = db.collection("t");
        Doc d = new Doc();
        d.setInt("n", 10);
        d.setBool("flag", true);
        c.insert(d);
        Doc q = new Doc();

        c.updateOps(q, List.of(Op.min("n", 5L)));
        Doc got = c.get(1);
        UTest.eq(got.getInt("n"), 5, "min replaces greater");

        c.updateOps(q, List.of(Op.min("n", 7L)));
        UTest.eq(got.getInt("n"), 5, "min keeps smaller");

        c.updateOps(q, List.of(Op.max("n", 8L)));
        UTest.eq(got.getInt("n"), 8, "max replaces smaller");

        c.updateOps(q, List.of(Op.max("missing", 3L)));
        UTest.eq(got.getInt("missing"), 3, "max fills missing");

        c.updateOps(q, List.of(Op.toggle("flag")));
        UTest.check(!got.getBool("flag"), "toggle flips true->false");
        c.updateOps(q, List.of(Op.toggle("flag")));
        UTest.check(got.getBool("flag"), "toggle flips back");
        c.updateOps(q, List.of(Op.toggle("fresh")));
        UTest.check(got.getBool("fresh"), "missing toggles to true");
    }

    public static void testOpsTimestampRenameRemove() {
        Database db = Database.memory();
        Collection c = db.collection("t");
        Doc d = new Doc();
        d.setInt("old", 42);
        d.setInt("gone", 1);
        c.insert(d);
        Doc q = new Doc();

        c.updateOps(q, List.of(Op.currentTimestamp("seen_at"),
                Op.renameField("old", "renamed"),
                Op.removeField("gone")));
        Doc got = c.get(1);

        String ts = got.getStr("seen_at");
        UTest.notNull(ts, "timestamp set");
        UTest.check(ts.length() >= 19 && ts.indexOf('T') >= 0,
                "ISO-8601 shape");
        UTest.eq(got.getInt("renamed"), 42, "rename moved value");
        UTest.check(!got.has("old"), "old name gone");
        UTest.check(!got.has("gone"), "removed field gone");
    }

    public static void testOpsIdImmutable() {
        Database db = Database.memory();
        Collection c = db.collection("t");
        Doc d = new Doc();
        d.setInt("n", 1);
        c.insert(d);
        Doc q = new Doc();

        boolean threw = false;
        try {
            c.updateOps(q, List.of(Op.set("_id", 99L)));
        } catch (ConstraintException e) {
            threw = true;
        }
        UTest.check(threw, "set _id rejected");
        UTest.eq(c.get(1).getInt("n"), 1, "doc untouched");

        threw = false;
        try {
            c.updateOps(q, List.of(Op.increment("_id", 1)));
        } catch (ConstraintException e) {
            threw = true;
        }
        UTest.check(threw, "inc _id rejected");

        threw = false;
        try {
            c.updateOps(q, List.of(Op.renameField("_id", "id2")));
        } catch (ConstraintException e) {
            threw = true;
        }
        UTest.check(threw, "rename _id rejected");
        UTest.eq(c.get(1).getId(), 1, "id still 1");

        /* whole payload rejected before ANY op runs */
        threw = false;
        try {
            c.updateOps(q, List.of(Op.set("role", "admin"),
                    Op.unset("_id")));
        } catch (ConstraintException e) {
            threw = true;
        }
        UTest.check(threw, "mixed payload rejected");
        UTest.check(!c.get(1).has("role"), "first op not applied");
    }

    public static void testOpsUpdateById() {
        Database db = Database.memory();
        Collection c = db.collection("t");
        Doc d = new Doc();
        d.setInt("n", 1);
        c.insert(d);

        UTest.check(c.updateByIdOps(1, List.of(Op.increment("n", 10))),
                "by id ok");
        UTest.eq(c.get(1).getInt("n"), 11, "applied");
        UTest.check(!c.updateByIdOps(42, List.of(Op.increment("n", 10))),
                "missing id");
    }
}
