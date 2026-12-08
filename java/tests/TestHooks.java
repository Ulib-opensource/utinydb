/**
 * TestHooks — before/after middleware hooks
 * (python collection.before|after / HookManager parity).
 *
 * Java aborts a hook by throwing a RuntimeException (python raises)
 * — it propagates out of the operation the same way.
 */
import utinydb.Collection;
import utinydb.Database;
import utinydb.Doc;
import utinydb.Op;

import java.util.List;

public final class TestHooks {

    private TestHooks() {
    }

    /** Counts hook fires and remembers the last seen value. */
    private static final class Ctx {
        int fired;
        String last = "";

        void bump() {
            fired++;
        }

        void note(String v) {
            last = v;
        }
    }

    public static void testHooksBeforeInsert() {
        Database db = Database.memory();
        Collection users = db.collection("users");
        Ctx ctx = new Ctx();
        users.before("insert", d -> {
            ctx.bump();
            d.setStr("status", "active");
            return null;                     // keep (mutated) doc
        });

        Doc in = new Doc();
        in.setStr("name", "Alice");
        Doc out = users.insert(in);
        UTest.eq(ctx.fired, 1, "hook fired");
        UTest.eqObj(out.getStr("status"), "active",
                "hook transformed the doc");
        UTest.eq(users.docCount(), 1, "doc stored");
    }

    public static void testHooksAfterInsert() {
        Database db = Database.memory();
        Collection users = db.collection("users");
        Ctx ctx = new Ctx();
        users.after("insert", d -> {
            ctx.bump();
            ctx.note(d.getStr("name"));
        });

        Doc in = new Doc();
        in.setStr("name", "Alice");
        users.insert(in);
        UTest.eq(ctx.fired, 1, "after hook fired");
        UTest.eqObj(ctx.last, "Alice", "saw the stored doc");
    }

    public static void testHooksBeforeUpdate() {
        Database db = Database.memory();
        Collection users = db.collection("users");
        Doc seed = new Doc();
        seed.setStr("name", "Alice");
        users.insert(seed);

        Ctx before = new Ctx();
        Ctx after = new Ctx();
        users.before("update", payload -> {
            before.bump();
            payload.setStr("touched", "yes");
            return null;
        });
        users.after("update", d -> {
            after.bump();
            ctx_note(after, d);
        });

        Doc patch = new Doc();
        patch.setInt("age", 25);
        UTest.eq(users.update(new Doc(), patch), 1,
                "one doc updated");
        UTest.eq(before.fired, 1, "before_update fired");
        UTest.eq(after.fired, 1, "after_update fired");
        Doc got = users.get(1);
        UTest.eq(got.getInt("age"), 25, "patch applied");
        UTest.eqObj(got.getStr("touched"), "yes",
                "before_update transformed the payload");
        UTest.eqObj(after.last, "25", "after_update saw commit");
    }

    private static void ctx_note(Ctx ctx, Doc d) {
        ctx.note(String.valueOf(d.getInt("age")));
    }

    public static void testHooksRejectInsert() {
        Database db = Database.memory();
        Collection users = db.collection("users");
        Ctx ctx = new Ctx();
        users.before("insert", d -> {
            ctx.bump();
            throw new IllegalStateException("name is required");
        });

        Doc in = new Doc();
        in.setInt("age", 25);
        boolean threw = false;
        try {
            users.insert(in);
        } catch (IllegalStateException e) {
            threw = true;
        }
        UTest.check(threw, "insert rejected (hook threw)");
        UTest.eq(ctx.fired, 1, "hook fired");
        UTest.eq(users.docCount(), 0, "nothing stored");
    }

    public static void testHooksRejectUpdate() {
        Database db = Database.memory();
        Collection users = db.collection("users");
        Doc seed = new Doc();
        seed.setInt("age", 1);
        users.insert(seed);

        Ctx ctx = new Ctx();
        users.before("update", payload -> {
            ctx.bump();
            throw new IllegalStateException("blocked");
        });

        Doc patch = new Doc();
        patch.setInt("age", 99);
        boolean threw = false;
        try {
            users.update(new Doc(), patch);
        } catch (IllegalStateException e) {
            threw = true;
        }
        UTest.check(threw, "update aborted");
        UTest.eq(users.get(1).getInt("age"), 1,
                "doc unchanged (no half update)");
    }

    public static void testHooksReplacePayload() {
        Database db = Database.memory();
        Collection col = db.collection("t");
        Ctx ctx = new Ctx();
        users_before_replace(col, ctx);

        Doc in = new Doc();
        in.setStr("name", "original");
        Doc out = col.insert(in);
        UTest.eq(ctx.fired, 1, "hook fired");
        UTest.eqObj(out.getStr("name"), "replaced",
                "replacement used");
        UTest.eq(col.docCount(), 1, "one doc");
    }

    private static void users_before_replace(Collection col, Ctx ctx) {
        col.before("insert", d -> {
            ctx.bump();
            Doc fresh = new Doc();
            fresh.setStr("name", "replaced");
            return fresh;                    // substitute
        });
    }

    public static void testHooksDelete() {
        Database db = Database.memory();
        Collection users = db.collection("users");
        Doc a = new Doc();
        a.setStr("name", "Alice");
        users.insert(a);
        Doc b = new Doc();
        b.setStr("name", "Bob");
        users.insert(b);

        Ctx before = new Ctx();
        Ctx after = new Ctx();
        users.before("delete", d -> {
            before.bump();
            before.note(String.valueOf(d.getId()));
            return null;                     // return discarded
        });
        users.after("delete", d -> {
            after.bump();
            after.note(d.getStr("name"));
        });

        UTest.eq(users.remove(new Doc()), 2, "both deleted");
        UTest.eq(before.fired, 2, "before_delete fired per doc");
        UTest.eq(after.fired, 2, "after_delete fired per doc");
        UTest.eqObj(after.last, "Bob",
                "after_delete saw the removed doc's data");
        UTest.eq(users.docCount(), 0, "collection empty");
    }

    public static void testHooksOps() {
        Database db = Database.memory();
        Collection col = db.collection("t");
        Doc seed = new Doc();
        seed.setInt("n", 1);
        col.insert(seed);

        Ctx ctx = new Ctx();
        col.beforeUpdateOps(ops -> {
            ctx.bump();
            ctx.note(String.valueOf(ops.size()));
        });

        List<Op> ops = List.of(Op.increment("n", 4));
        UTest.eq(col.updateOps(new Doc(), ops), 1,
                "ops update applied");
        UTest.eq(ctx.fired, 1, "ops hook fired");
        UTest.eqObj(ctx.last, "1", "saw the op list");
        UTest.eq(col.get(1).getInt("n"), 5, "value incremented");

        // abort path: a throwing ops hook stops the update
        col.beforeUpdateOps(ops2 -> {
            throw new IllegalStateException("blocked");
        });
        List<Op> ops2 = List.of(Op.increment("n", 10));
        boolean threw = false;
        try {
            col.updateOps(new Doc(), ops2);
        } catch (IllegalStateException e) {
            threw = true;
        }
        UTest.check(threw, "ops update aborted");
        UTest.eq(col.get(1).getInt("n"), 5, "value unchanged");
    }

    public static void testHooksOrder() {
        Database db = Database.memory();
        Collection col = db.collection("t");
        int[] seq = {0};
        int[] firstAt = {0};
        int[] secondAt = {0};
        col.before("insert", d -> {
            if (firstAt[0] == 0) firstAt[0] = ++seq[0];
            return null;
        });
        col.before("insert", d -> {
            if (secondAt[0] == 0) secondAt[0] = ++seq[0];
            return null;
        });

        Doc d = new Doc();
        d.setStr("v", "x");
        col.insert(d);
        UTest.eq(firstAt[0], 1, "first hook ran first");
        UTest.eq(secondAt[0], 2, "second hook ran second");
    }

    public static void testHooksByIdPaths() {
        Database db = Database.memory();
        Collection col = db.collection("t");
        Doc seed = new Doc();
        seed.setInt("n", 1);
        Doc stored = col.insert(seed);
        int id = stored.getId();

        Ctx ctx = new Ctx();
        col.before("update", payload -> {
            ctx.bump();
            payload.setStr("touched", "yes");
            return null;
        });
        col.before("delete", d -> {
            ctx.bump();
            return null;
        });

        Doc patch = new Doc();
        patch.setInt("n", 2);
        UTest.check(col.updateById(id, patch), "updateById ran");
        UTest.eqObj(col.get(id).getStr("touched"), "yes",
                "updateById fired before_update");

        UTest.check(col.removeById(id), "removeById ran");
        UTest.eq(ctx.fired, 2, "removeById fired before_delete");
        UTest.eq(col.docCount(), 0, "doc gone");
    }
}
