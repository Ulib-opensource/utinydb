import utinydb.Collection;
import utinydb.Database;
import utinydb.Doc;

import java.util.NoSuchElementException;

/** Error policy, name validation, bool statuses, _id immutability. */
public final class TestApi {

    static void testValidCollectionNames() {
        UTest.check(Database.validName("users"), "simple name ok");
        UTest.check(Database.validName("_x9-Ab"), "charset ok");
        UTest.check(Database.validName("_"), "underscore ok");
        UTest.check(!Database.validName(""), "empty rejected");
        UTest.check(!Database.validName(null), "null rejected");
        UTest.check(!Database.validName("_meta"), "_meta reserved");
        UTest.check(!Database.validName("9lives"), "must not start with digit");
        UTest.check(!Database.validName("a b"), "space rejected");
        UTest.check(!Database.validName("a\"b"), "quote rejected");
        UTest.check(!Database.validName("a.b"), "dot rejected");
        UTest.check(!Database.validName("x".repeat(65)), "too long rejected");
        UTest.check(Database.validName("x".repeat(64)), "64 chars ok");

        Database db = Database.memory();
        boolean threw = false;
        try {
            db.collection("bad name");
        } catch (IllegalArgumentException e) {
            threw = true;
        }
        UTest.check(threw, "invalid name throws IllegalArgumentException");
        threw = false;
        try {
            db.collection("_meta");
        } catch (IllegalArgumentException e) {
            threw = true;
        }
        UTest.check(threw, "_meta throws IllegalArgumentException");
        UTest.eq(db.collectionCount(), 0, "failed creates leave nothing behind");
    }

    static void testCollectionAccess() {
        Database db = Database.memory();
        Doc d = new Doc();
        d.setStr("name", "Alice");
        db.collection("users").insert(d);

        // read access that never creates
        Collection users = db.requireCollection("users");
        UTest.eq(users.count(), 1, "requireCollection works");
        UTest.isNull(db.findCollection("missing"), "findCollection missing");
        UTest.notNull(db.findCollection("users"), "findCollection found");

        boolean threw = false;
        try {
            db.requireCollection("missing");
        } catch (NoSuchElementException e) {
            threw = true;
        }
        UTest.check(threw, "requireCollection on missing throws NoSuchElementException");

        // creating via collection() must not disturb existing data
        db.collection("users");
        UTest.eq(db.collectionCount(), 1, "same collection, no duplicate");
        UTest.eq(db.collection("users").count(), 1, "data intact");
    }

    static void testBoolStatus() {
        Database db = Database.memory();
        Collection users = db.collection("users");
        Doc d = new Doc();
        d.setStr("name", "Alice");
        users.insert(d);

        UTest.check(users.updateById(1, new Doc()), "updateById existing -> true");
        UTest.check(!users.updateById(99, new Doc()), "updateById missing -> false");
        UTest.check(users.removeById(1), "removeById existing -> true");
        UTest.check(!users.removeById(1), "removeById missing -> false");
        UTest.eq(users.count(), 0, "doc actually removed");
    }

    static void testIdImmutable() {
        // a fresh doc (no real id yet): _id still behaves like a normal field
        Doc fresh = new Doc();
        fresh.setInt("_id", 7);
        fresh.removeField("_id");
        UTest.check(!fresh.has("_id"), "fresh doc can drop its _id field");

        Database db = Database.memory();
        Collection users = db.collection("users");
        Doc user = new Doc();
        user.setStr("name", "Alice");
        user.setInt("_id", 999);          // user-supplied _id: overwritten on insert
        Doc stored = users.insert(user);
        UTest.eq(stored.getId(), 1, "insert assigns id 1");
        UTest.eq(stored.getInt("_id"), 1, "user _id not applied on insert");

        // update() never applies "_id" from data
        Doc patch = new Doc();
        patch.setInt("_id", 55);
        patch.setStr("name", "Bob");
        users.updateById(1, patch);
        UTest.eq(users.get(1).getInt("_id"), 1, "update skips _id");
        UTest.eq(users.get(1).getId(), 1, "update keeps id");

        // set*/removeField on a stored doc are ignored
        Doc storedPtr = users.get(1);
        storedPtr.setInt("_id", 42);
        storedPtr.setStr("_id", "nope");
        UTest.eq(storedPtr.getInt("_id"), 1, "set*(_id) ignored on stored doc");
        storedPtr.removeField("_id");
        UTest.check(storedPtr.has("_id"), "removeField(_id) ignored on stored doc");
    }

    static void testExistsId() {
        Database db = Database.memory();
        Collection users = db.collection("users");
        Doc d = new Doc();
        d.setStr("name", "Alice");
        users.insert(d);

        UTest.check(users.existsId(1), "existing id");
        UTest.check(!users.existsId(42), "missing id");
        UTest.check(!users.existsId(-1), "negative id");
    }

    static void testMutationHandles() {
        // Documented escape hatch: mutating a live handle bypasses update()
        // (no auto-save triggered) — the const-like read API is
        // requireCollection + not calling setters.
        Database db = Database.memory();
        Collection users = db.collection("users");
        Doc d = new Doc();
        d.setStr("name", "Alice");
        users.insert(d);

        Doc live = users.get(1);
        live.setInt("age", 30);           // direct write (documented escape hatch)
        UTest.eq(users.get(1).getInt("age"), 30, "live handle is writable");

        Doc patch = new Doc();
        patch.setInt("age", 31);
        users.updateById(1, patch);
        UTest.eq(users.get(1).getInt("age"), 31, "update merged over direct write");
        UTest.eqObj(users.get(1).getStr("name"), "Alice", "other fields kept");
    }

    static void testAutoSaveToggles() {
        Database db = Database.memory();
        UTest.check(!db.isAutoSave(), "memory db has auto-save off");
        UTest.check(!db.isDirty(), "clean initially");
        db.collection("c").insert(new Doc());
        UTest.check(db.isDirty(), "memory insert marks dirty");
        UTest.check(db.save(), "memory save is a no-op true");
        UTest.check(!db.isDirty(), "save clears dirty");
        UTest.eqObj(db.path(), "", "memory path is empty");
        UTest.check(db.lastSaveOk(), "memory lastSaveOk");
    }
}
