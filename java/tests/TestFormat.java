import utinydb.Database;
import utinydb.Doc;

import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.Paths;

/** File format: atomic writes, _meta policy, _id policy, cross-language fixtures. */
public final class TestFormat {

    private static void delete(Path... paths) {
        for (Path p : paths) {
            try {
                Files.deleteIfExists(p);
            } catch (IOException ignored) {
            }
        }
    }

    private static void write(Path p, String content) throws IOException {
        Files.write(p, content.getBytes(StandardCharsets.UTF_8));
    }

    static void testAtomicNoTmpLeft() throws IOException {
        Path path = Paths.get("test_atomic.json");
        Path tmp = Paths.get("test_atomic.json.tmp");
        delete(path, tmp);
        Database db = Database.open(path.toString());
        Doc d = new Doc();
        d.setStr("v", "x");
        db.collection("c").insert(d);
        UTest.check(db.save(), "save ok");
        UTest.check(!Files.exists(tmp), "no .tmp left behind");
        UTest.check(Files.exists(path), "target file exists");
        db.close();
        delete(path);
    }

    static void testMetaNotACollection() throws IOException {
        Path path = Paths.get("test_meta.json");
        delete(path);
        write(path, "{\"_meta\":{\"version\":1}}");
        Database db = Database.open(path.toString());
        UTest.notNull(db, "open ok");
        UTest.eq(db.collectionCount(), 0, "_meta is not a collection");
        db.close();
        delete(path);
    }

    static void testNewerVersionRejected() throws IOException {
        Path path = Paths.get("test_ver.json");
        delete(path);
        write(path, "{\"_meta\":{\"version\":2},\"c\":[{\"_id\":1}]}");
        Database db = Database.open(path.toString());
        UTest.notNull(db, "open returns a db");
        UTest.eq(db.collectionCount(), 0, "newer version -> empty (documented)");
        db.close();

        // reload with the newer version also fails
        write(path, "{\"_meta\":{\"version\":2}}");
        Database db2 = Database.open(path.toString());
        UTest.check(!db2.reload(), "reload newer version -> false");
        db2.close();
        delete(path);
    }

    static void testDuplicateIdRejected() throws IOException {
        Path path = Paths.get("test_dup.json");
        delete(path);
        write(path, "{\"_meta\":{\"version\":1},\"c\":"
                + "[{\"_id\":1,\"a\":1},{\"_id\":1,\"b\":2}]}");
        Database db = Database.open(path.toString());
        UTest.notNull(db, "open ok");
        UTest.eq(db.collectionCount(), 0, "duplicate _id -> empty");
        db.close();
        delete(path);
    }

    static void testBadIdRejected() throws IOException {
        Path path = Paths.get("test_badid.json");
        delete(path);

        // _id must be an int
        write(path, "{\"_meta\":{\"version\":1},\"c\":[{\"_id\":\"x\"}]}");
        Database db = Database.open(path.toString());
        UTest.eq(db.collectionCount(), 0, "string _id -> empty");
        db.close();

        // _id must be >= 1
        write(path, "{\"_meta\":{\"version\":1},\"c\":[{\"_id\":0}]}");
        Database db2 = Database.open(path.toString());
        UTest.eq(db2.collectionCount(), 0, "_id 0 -> empty");
        db2.close();

        write(path, "{\"_meta\":{\"version\":1},\"c\":[{\"_id\":-3}]}");
        Database db3 = Database.open(path.toString());
        UTest.eq(db3.collectionCount(), 0, "negative _id -> empty");
        db3.close();
        delete(path);
    }

    static void testMissingIdRepaired() throws IOException {
        Path path = Paths.get("test_repair.json");
        delete(path);
        write(path, "{\"_meta\":{\"version\":1},\"c\":[{\"a\":1},{\"a\":2}]}");
        Database db = Database.open(path.toString());
        UTest.notNull(db, "open ok");
        UTest.eq(db.collection("c").count(), 2, "both docs loaded");
        UTest.eq(db.collection("c").get(1).getId(), 1, "first repaired id 1");
        UTest.eq(db.collection("c").get(2).getId(), 2, "second repaired id 2");
        UTest.eq(db.collection("c").get(2).getInt("_id"), 2, "_id field written");
        // next insert continues after the repaired ids
        Doc d = new Doc();
        d.setStr("a", "3");
        Doc ins = db.collection("c").insert(d);
        UTest.eq(ins.getId(), 3, "auto-increment continues");
        db.close();
        delete(path);
    }

    static void testReservedNameThrows() {
        Database db = Database.memory();
        boolean threw = false;
        try {
            db.collection("_meta");
        } catch (IllegalArgumentException e) {
            threw = true;
        }
        UTest.check(threw, "collection(\"_meta\") throws");
        threw = false;
        try {
            db.collection("");
        } catch (IllegalArgumentException e) {
            threw = true;
        }
        UTest.check(threw, "collection(\"\") throws");
    }

    static void testInsertIgnoresUserId() {
        Database db = Database.memory();
        Doc d = new Doc();
        d.setStr("name", "x");
        d.setInt("_id", 999);   // user-supplied id on a fresh doc
        Doc stored = db.collection("c").insert(d);
        UTest.eq(stored.getId(), 1, "auto id wins");
        UTest.eq(stored.getInt("_id"), 1, "_id field is the auto id");
        // and a second insert cannot collide with 999
        Doc stored2 = db.collection("c").insert(new Doc());
        UTest.eq(stored2.getId(), 2, "ids keep counting from 1");
    }

    static void testUpdateCannotChangeId() {
        Database db = Database.memory();
        db.collection("c").insert(new Doc());
        Doc patch = new Doc();
        patch.setInt("_id", 42);
        patch.setStr("v", "hello");
        db.collection("c").updateById(1, patch);
        UTest.eq(db.collection("c").get(1).getId(), 1, "id unchanged");
        UTest.eq(db.collection("c").get(1).getInt("_id"), 1, "_id field unchanged");
        UTest.eqObj(db.collection("c").get(1).getStr("v"), "hello", "other fields applied");
    }

    static void testCrossLanguageFixtures() {
        // The same files must load in Python, C, C++ and Java.
        Path basic = Paths.get("../c/tests/fixtures/v1_basic.json");
        if (!Files.exists(basic)) {
            UTest.check(false, "C fixture missing: " + basic.toAbsolutePath());
            return;
        }
        {
            Database db = Database.open(basic.toString());
            UTest.notNull(db, "open v1_basic");
            UTest.eq(db.collectionCount(), 2, "users + logs");
            UTest.eq(db.collection("users").count(), 2, "two users");
            UTest.eqObj(db.collection("users").get(1).getStr("name"), "Alice", "Alice");
            UTest.eq(db.collection("users").get(1).getInt("age"), 30, "Alice age (int)");
            UTest.eq(db.collection("users").get(2).getType("age").ordinal(),
                    utinydb.ValType.DOUBLE.ordinal(), "Bob age is a double");
            UTest.eqD(db.collection("users").get(2).getDbl("age"), 25.5, "Bob age 25.5");
            UTest.check(db.collection("users").get(1).getBool("active"), "Alice active");
            UTest.check(!db.collection("users").get(2).getBool("active"), "Bob inactive");
            UTest.eq(db.collection("logs").count(), 0, "empty collection kept");
            db.close();
        }
        {
            // legacy file without _meta: accepted, version defaults to 1
            Path legacy = Paths.get("../c/tests/fixtures/v1_legacy.json");
            Database db = Database.open(legacy.toString());
            UTest.notNull(db, "open legacy (no _meta)");
            UTest.eq(db.collection("users").count(), 1, "legacy user loaded");
            UTest.eqObj(db.collection("users").get(1).getStr("name"), "Legacy", "legacy name");
            db.close();
        }
        {
            // unicode escapes incl. a surrogate pair + control chars
            Path uni = Paths.get("../c/tests/fixtures/v1_unicode.json");
            Database db = Database.open(uni.toString());
            UTest.notNull(db, "open unicode");
            Doc d = db.collection("i18n").get(1);
            UTest.eqObj(d.getStr("greeting"), "café ✓ 🌍", "unicode greeting");
            UTest.eqObj(d.getStr("escaped"), "Aé€", "escaped string");
            UTest.eq(d.getStr("ctrl").length(), 3, "control char kept");
            UTest.eq(d.getStr("ctrl").charAt(1), 1, "u0001 decoded");
            db.close();
        }
    }

    static void testWriteFormatRoundtrip() throws IOException {
        // what we write must be readable by the other implementations:
        // _meta first, version 1, flat scalar values, _id on every doc
        Path path = Paths.get("test_fmt_rt.json");
        delete(path);
        Database db = Database.open(path.toString());
        Doc d = new Doc();
        d.setStr("name", "Alice");
        d.setInt("age", 30);
        d.setDbl("score", 4.5);
        d.setBool("ok", true);
        d.setNull("note");
        db.collection("users").insert(d);
        db.collection("empty");
        UTest.check(db.save(), "save");
        db.close();

        String json = new String(Files.readAllBytes(path), StandardCharsets.UTF_8);
        int iMeta = json.indexOf("\"_meta\"");
        int iUsers = json.indexOf("\"users\"");
        int iEmpty = json.indexOf("\"empty\"");
        UTest.check(iMeta >= 0 && iMeta < iUsers, "_meta written first");
        UTest.check(iUsers < iEmpty, "collections after _meta");
        UTest.check(json.contains("\"version\": 1"), "version 1");
        UTest.check(json.contains("\"_id\": 1"), "_id present");
        db = Database.open(path.toString());
        Doc back = db.collection("users").get(1);
        UTest.eqObj(back.getStr("name"), "Alice", "name roundtrip");
        UTest.eq(back.getInt("age"), 30, "int roundtrip");
        UTest.eqD(back.getDbl("score"), 4.5, "double roundtrip");
        UTest.check(back.getBool("ok"), "bool roundtrip");
        UTest.check(back.has("note"), "null roundtrip");
        db.close();
        delete(path);
    }
}
