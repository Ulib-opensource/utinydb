/**
 * TestSchema — schema validation + light foreign keys
 * (python test_schema_constraints.py parity).
 *
 * Violations raise ConstraintException (python ConstraintError);
 * a bad default at declaration raises IllegalArgumentException
 * (python QueryError).
 */
import utinydb.Collection;
import utinydb.ConstraintException;
import utinydb.Database;
import utinydb.Doc;
import utinydb.FieldSpec;
import utinydb.ValType;

import java.util.Map;

public final class TestSchema {

    private TestSchema() {
    }

    public static void testRequired() {
        Database db = Database.memory();
        Collection users = db.collection("users");
        users.schema(Map.of("name",
                FieldSpec.of(ValType.STRING).required()));

        Doc in = new Doc();
        in.setStr("name", "Alice");
        users.insert(in);

        Doc bad = new Doc();
        bad.setInt("age", 30);
        boolean threw = false;
        try {
            users.insert(bad);
        } catch (ConstraintException e) {
            threw = true;
        }
        UTest.check(threw, "missing required field rejected");
        UTest.eq(users.count(), 1, "only Alice stored");
    }

    public static void testType() {
        Database db = Database.memory();
        Collection users = db.collection("users");
        users.schema(Map.of("age", FieldSpec.of(ValType.INT)));

        Doc in = new Doc();
        in.setInt("age", 30);
        users.insert(in);

        Doc bad = new Doc();
        bad.setStr("age", "old");
        boolean threw = false;
        try {
            users.insert(bad);
        } catch (ConstraintException e) {
            threw = true;
        }
        UTest.check(threw, "wrong type rejected");
    }

    public static void testBoolNotAcceptedForInt() {
        Database db = Database.memory();
        Collection users = db.collection("users");
        users.schema(Map.of("age", FieldSpec.of(ValType.INT)));

        Doc bad = new Doc();
        bad.setBool("age", true);
        boolean threw = false;
        try {
            users.insert(bad);
        } catch (ConstraintException e) {
            threw = true;
        }
        UTest.check(threw, "bool rejected for int field");
    }

    public static void testIntAcceptedForDoubleField() {
        Database db = Database.memory();
        Collection users = db.collection("users");
        users.schema(Map.of("score", FieldSpec.of(ValType.DOUBLE)));

        Doc in = new Doc();
        in.setInt("score", 5);        /* int OK for a double field */
        users.insert(in);
        UTest.eq(users.count(), 1, "int accepted for double field");
    }

    public static void testAllowedValues() {
        Database db = Database.memory();
        Collection users = db.collection("users");
        users.schema(Map.of("role", FieldSpec.in("admin", "user")));

        Doc in = new Doc();
        in.setStr("role", "admin");
        users.insert(in);

        Doc bad = new Doc();
        bad.setStr("role", "god");
        boolean threw = false;
        try {
            users.insert(bad);
        } catch (ConstraintException e) {
            threw = true;
        }
        UTest.check(threw, "value outside in-list rejected");
    }

    public static void testDefaultAppliedOnInsert() {
        Database db = Database.memory();
        Collection users = db.collection("users");
        users.schema(Map.of("plan",
                FieldSpec.of(ValType.STRING).defaultValue("free")));

        Doc in = new Doc();
        in.setStr("name", "A");
        Doc out = users.insert(in);
        UTest.eqObj(out.getStr("plan"), "free", "default applied");
    }

    public static void testDefaultNotAppliedOnUpdate() {
        Database db = Database.memory();
        Collection users = db.collection("users");

        Doc in = new Doc();
        in.setStr("name", "A");
        users.insert(in);              /* before the schema exists */

        users.schema(Map.of("plan",
                FieldSpec.of(ValType.STRING).defaultValue("free")));

        Doc q = new Doc();
        q.setStr("name", "A");
        Doc p = new Doc();
        p.setStr("name", "B");
        users.update(q, p);

        Doc q2 = new Doc();
        q2.setStr("name", "B");
        Doc r = users.findOne(q2);
        UTest.check(r != null, "updated doc found");
        UTest.check(!r.has("plan"),
                "update never back-fills defaults");
    }

    public static void testCheckFunction() {
        Database db = Database.memory();
        Collection users = db.collection("users");
        users.schema(Map.of("age", FieldSpec.of(ValType.INT)
                .check(v -> v instanceof Long l && l >= 0 && l <= 150)));

        Doc in = new Doc();
        in.setInt("age", 30);
        users.insert(in);

        Doc bad = new Doc();
        bad.setInt("age", 999);
        boolean threw = false;
        try {
            users.insert(bad);
        } catch (ConstraintException e) {
            threw = true;
        }
        UTest.check(threw, "failed check rejected");
    }

    public static void testValidationOnUpdate() {
        Database db = Database.memory();
        Collection users = db.collection("users");
        users.schema(Map.of("age", FieldSpec.of(ValType.INT)));

        Doc in = new Doc();
        in.setInt("age", 30);
        users.insert(in);

        Doc q = new Doc();
        q.setInt("age", 30);
        Doc p = new Doc();
        p.setStr("age", "nope");
        boolean threw = false;
        try {
            users.update(q, p);
        } catch (ConstraintException e) {
            threw = true;
        }
        UTest.check(threw, "invalid update rejected");
    }

    public static void testFailedUpdateLeavesDocIntact() {
        Database db = Database.memory();
        Collection users = db.collection("users");
        users.schema(Map.of("age", FieldSpec.of(ValType.INT)));

        Doc in = new Doc();
        in.setStr("name", "A");
        in.setInt("age", 30);
        users.insert(in);

        Doc q = new Doc();
        q.setStr("name", "A");
        Doc p = new Doc();
        p.setStr("age", "bad");
        boolean threw = false;
        try {
            users.update(q, p);
        } catch (ConstraintException e) {
            threw = true;
        }
        UTest.check(threw, "invalid update rejected");

        Doc q2 = new Doc();
        q2.setStr("name", "A");
        Doc r = users.findOne(q2);
        UTest.check(r != null, "doc still there");
        UTest.eq(r.getInt("age"), 30,
                "doc unchanged — no half-applied update");
    }

    public static void testSchemaIsSessionLevel() {
        Database db = Database.memory();
        Collection users = db.collection("users");
        users.schema(Map.of("age",
                FieldSpec.of(ValType.INT).required()));

        UTest.eq(users.schemaFields().size(), 1, "one field");
        UTest.eqObj(users.schemaFields().get(0), "age", "field name");

        /* same session, same object — schema still there */
        Collection again = db.collection("users");
        UTest.check(again == users, "same collection object");
        UTest.eq(again.schemaFields().size(), 1, "schema kept");
    }

    public static void testBadDefaultRejected() {
        Database db = Database.memory();
        Collection users = db.collection("users");
        boolean threw = false;
        try {
            users.schema(Map.of("age",
                    FieldSpec.of(ValType.INT).defaultValue("not-int")));
        } catch (IllegalArgumentException e) {
            threw = true;
        }
        UTest.check(threw, "bad default rejected (python QueryError)");
    }

    public static void testFkOk() {
        Database db = Database.memory();
        Doc t = new Doc();
        t.setStr("code", "t1");
        db.collection("teams").insert(t);

        Collection players = db.collection("players");
        players.foreignKey("team", "teams", "code");

        Doc p = new Doc();
        p.setStr("name", "P");
        p.setStr("team", "t1");
        players.insert(p);
        UTest.eq(players.count(), 1, "FK satisfied");
    }

    public static void testFkMissingRef() {
        Database db = Database.memory();
        Doc t = new Doc();
        t.setStr("code", "t1");
        db.collection("teams").insert(t);

        Collection players = db.collection("players");
        players.foreignKey("team", "teams", "code");

        Doc p = new Doc();
        p.setStr("name", "P");
        p.setStr("team", "nope");
        boolean threw = false;
        try {
            players.insert(p);
        } catch (ConstraintException e) {
            threw = true;
        }
        UTest.check(threw, "dangling FK rejected");
    }

    public static void testFkNoneAllowed() {
        Database db = Database.memory();
        Collection players = db.collection("players");
        players.foreignKey("team", "teams", "code");

        Doc p = new Doc();
        p.setStr("name", "P");
        players.insert(p);            /* missing field -> no check */
        UTest.eq(players.count(), 1, "absent FK field allowed");
    }

    public static void testFkDefaultRefsId() {
        Database db = Database.memory();
        Doc t = new Doc();
        t.setStr("code", "t1");
        Doc team = db.collection("teams").insert(t);
        long teamId = team.getId();

        Collection players = db.collection("players");
        players.foreignKey("team_id", "teams");   /* refs _id */

        Doc p = new Doc();
        p.setStr("name", "P");
        p.setInt("team_id", teamId);
        players.insert(p);

        Doc bad = new Doc();
        bad.setStr("name", "Q");
        bad.setInt("team_id", 9999);
        boolean threw = false;
        try {
            players.insert(bad);
        } catch (ConstraintException e) {
            threw = true;
        }
        UTest.check(threw, "unknown _id rejected");
    }

    public static void testFkValidatedOnUpdate() {
        Database db = Database.memory();
        Doc t = new Doc();
        t.setStr("code", "t1");
        db.collection("teams").insert(t);

        Collection players = db.collection("players");
        players.foreignKey("team", "teams", "code");

        Doc p = new Doc();
        p.setStr("name", "P");
        p.setStr("team", "t1");
        Doc ins = players.insert(p);

        Doc upd = new Doc();
        upd.setStr("team", "ghost");
        boolean threw = false;
        try {
            players.updateById(ins.getId(), upd);
        } catch (ConstraintException e) {
            threw = true;
        }
        UTest.check(threw, "FK validated on update");
    }
}
