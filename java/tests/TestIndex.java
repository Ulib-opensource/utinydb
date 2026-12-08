/**
 * TestIndex — field indexes + unique constraint
 * (c/tests/test_index.c parity — python index.py semantics).
 *
 * Indexes are persisted in _meta.indexes and rebuilt at open; a
 * unique violation raises UniqueException (IS-A ConstraintException,
 * python UniqueError < ConstraintError).
 */
import utinydb.Collection;
import utinydb.ConstraintException;
import utinydb.Database;
import utinydb.Doc;
import utinydb.ImportMode;
import utinydb.UniqueException;

import java.nio.file.Files;
import java.nio.file.Path;
import java.util.List;
import java.util.Map;

public final class TestIndex {

    private TestIndex() {
    }

    private static void rm(String path) {
        try {
            Files.deleteIfExists(Path.of(path));
        } catch (Exception e) {
            /* best effort */
        }
    }

    private static String read(String path) throws Exception {
        return Files.readString(Path.of(path));
    }

    private static boolean contains(String h, String n) {
        return h.contains(n);
    }

    /** two docs: Alice / Bob with unique emails */
    private static Database seed() {
        Database db = Database.memory();
        Collection users = db.collection("users");
        Doc a = new Doc();
        a.setStr("name", "Alice");
        a.setInt("age", 25);
        a.setStr("email", "a@mail.com");
        users.insert(a);
        Doc b = new Doc();
        b.setStr("name", "Bob");
        b.setInt("age", 30);
        b.setStr("email", "b@mail.com");
        users.insert(b);
        return db;
    }

    public static void testCreateIndex() {
        Database db = seed();
        Collection users = db.collection("users");
        users.createIndex("email");
        UTest.eq(users.indexes().size(), 1, "one index");
    }

    public static void testIndexFind() {
        Database db = seed();
        Collection users = db.collection("users");
        users.createIndex("email");

        Doc cond = new Doc();
        cond.setStr("email", "a@mail.com");
        List<Doc> r = users.find(cond);
        UTest.eq(r.size(), 1, "one hit");
        if (r.size() == 1) {
            UTest.check("Alice".equals(r.get(0).getStr("name")), "Alice");
        }
    }

    public static void testUniqueIndex() {
        Database db = seed();
        Collection users = db.collection("users");
        users.createUniqueIndex("email");

        Doc dup = new Doc();
        dup.setStr("name", "Charlie");
        dup.setStr("email", "a@mail.com");
        boolean threw = false;
        try {
            users.insert(dup);
        } catch (UniqueException e) {
            threw = true;
        }
        UTest.check(threw, "duplicate rejected");
        UTest.eq(users.count(), 2, "nothing stored");
    }

    public static void testDropIndex() {
        Database db = seed();
        Collection users = db.collection("users");
        users.createIndex("email");
        UTest.eq(users.indexes().size(), 1, "created");
        users.dropIndex("email");
        UTest.check(users.indexes().isEmpty(), "dropped");
    }

    public static void testCompositeIndex() {
        Database db = seed();
        Collection users = db.collection("users");
        users.createIndex("name", "age");
        UTest.eq(users.indexes().size(), 1, "composite created");
        UTest.eq(users.indexes().get(0).fields().size(), 2, "two fields");
    }

    public static void testIndexSameResults() {
        Database db = seed();
        Collection users = db.collection("users");

        Doc cond = new Doc();
        cond.setStr("email", "a@mail.com");
        List<Doc> r1 = users.find(cond);          /* without index */

        users.createIndex("email");
        List<Doc> r2 = users.find(cond);          /* with index */

        UTest.eq(r1.size(), r2.size(), "same size");
        if (r1.size() == 1 && r2.size() == 1) {
            UTest.check(r1.get(0).getStr("name")
                    .equals(r2.get(0).getStr("name")), "same doc");
        }
    }

    /* UniqueException IS-A ConstraintError (python hierarchy). */
    public static void testUniqueIsConstraintError() {
        UTest.check(new UniqueException("x") instanceof ConstraintException,
                "UniqueException IS-A ConstraintException");
        Database db = Database.memory();
        Collection users = db.collection("users");
        Doc a = new Doc();
        a.setStr("email", "x@y.z");
        users.insert(a);
        Doc b = new Doc();
        b.setStr("email", "x@y.z");
        users.insert(b);

        boolean threw = false;
        try {
            users.createUniqueIndex("email");
        } catch (ConstraintException e) {
            threw = true;
        }
        UTest.check(threw, "create unique on violating data throws");
    }

    public static void testUniqueIndexOnExistingData() {
        Database db = Database.memory();
        Collection users = db.collection("users");
        Doc a = new Doc();
        a.setStr("email", "a@b.c");
        users.insert(a);
        Doc b = new Doc();
        b.setStr("email", "a@b.c");
        users.insert(b);

        boolean threw = false;
        try {
            users.createUniqueIndex("email");
        } catch (ConstraintException e) {
            threw = true;
        }
        UTest.check(threw, "throws");
        UTest.check(users.indexes().isEmpty(), "NOT stored (python)");
    }

    public static void testUniqueSurvivesReload() throws Exception {
        String path = "/tmp/ut_java_idx_reload.json";
        rm(path);

        Database db1 = Database.open(path, false, false);
        Collection users = db1.collection("users");
        users.createUniqueIndex("email");
        Doc a = new Doc();
        a.setStr("email", "a@b.c");
        users.insert(a);
        UTest.check(db1.save(), "save");
        db1.close();

        Database db2 = Database.open(path);
        UTest.check(db2 != null, "reopen");
        if (db2 != null) {
            Collection u2 = db2.collection("users");
            List<Collection.IndexInfo> infos = u2.indexes();
            UTest.eq(infos.size(), 1, "index restored");
            if (infos.size() == 1) {
                UTest.check(infos.get(0).unique(), "still unique");
                UTest.eq(infos.get(0).fields().size(), 1, "one field");
                UTest.check(infos.get(0).fields().get(0).equals("email"),
                        "field = email");
            }
            /* unique still enforced after reload */
            Doc dup = new Doc();
            dup.setStr("email", "a@b.c");
            boolean threw = false;
            try {
                u2.insert(dup);
            } catch (UniqueException e) {
                threw = true;
            }
            UTest.check(threw, "dup rejected after reload");
        }
        rm(path);
    }

    /* open() policy: invalid content (unique violation during restore)
     * loads as an EMPTY database (documented). */
    public static void testManualUniqueViolationDetectedOnReload()
            throws Exception {
        String path = "/tmp/ut_java_idx_corrupt.json";
        rm(path);

        /* hand-written file: duplicate emails + declared unique index */
        Files.writeString(Path.of(path),
                "{\n"
                + "  \"_meta\": {\n"
                + "    \"version\": 1,\n"
                + "    \"indexes\": {\n"
                + "      \"users\": [\n"
                + "        {\"fields\": [\"email\"], \"unique\": true}\n"
                + "      ]\n"
                + "    }\n"
                + "  },\n"
                + "  \"users\": [\n"
                + "    {\"email\": \"a@b.c\", \"_id\": 1},\n"
                + "    {\"email\": \"a@b.c\", \"_id\": 2}\n"
                + "  ]\n"
                + "}\n");

        Database db = Database.open(path);
        UTest.check(db != null, "path itself is usable");
        if (db != null) {
            UTest.eq(db.collectionCount(), 0,
                    "empty database, no half-restore");
        }
        rm(path);
    }

    public static void testIndexOnNestedField() {
        Database db = Database.memory();
        Collection users = db.collection("users");

        Doc a = new Doc();
        a.setStr("name", "Alice");
        Map<String, Object> ca = new java.util.LinkedHashMap<>();
        ca.put("views", 10L);
        a.setValue("counters", ca);
        users.insert(a);

        Doc b = new Doc();
        b.setStr("name", "Bob");
        Map<String, Object> cb = new java.util.LinkedHashMap<>();
        cb.put("views", 10L);
        b.setValue("counters", cb);
        users.insert(b);

        users.createIndex("counters.views");

        Doc cond = new Doc();
        cond.setValue("counters.views", 10L);
        List<Doc> r = users.find(cond);
        UTest.eq(r.size(), 2, "both docs via dot path");
    }

    public static void testExportIncludesMeta() throws Exception {
        String path = "/tmp/ut_java_idx_export.json";
        rm(path);

        Database db = Database.open(path, false, false);
        Collection users = db.collection("users");
        users.createIndex("name");
        Doc a = new Doc();
        a.setStr("name", "Alice");
        users.insert(a);
        UTest.check(db.save(), "save");

        String json = read(path);
        UTest.check(contains(json, "\"_meta\""), "_meta present");
        UTest.check(contains(json, "\"indexes\""), "indexes present");
        UTest.check(contains(json, "\"users\""), "users present");
        UTest.check(contains(json, "\"name\""), "field present");
        UTest.check(contains(json, "\"unique\": false"), "unique flag");
        rm(path);
    }

    public static void testImportMergeKeepsLocal() throws Exception {
        String src = "/tmp/ut_java_idx_src.json";
        rm(src);

        /* source file: users with a doc, NO indexes */
        {
            Database sdb = Database.open(src, false, false);
            Collection susers = sdb.collection("users");
            Doc a = new Doc();
            a.setStr("name", "Alice");
            susers.insert(a);
            UTest.check(sdb.save(), "source saved");
        }

        /* target keeps its own local index across the import */
        Database db = Database.memory();
        Collection users = db.collection("users");
        users.createIndex("name");
        UTest.check(db.importFrom(src, ImportMode.MERGE), "import ok");

        List<Collection.IndexInfo> infos = users.indexes();
        UTest.eq(infos.size(), 1, "local index kept");
        if (infos.size() == 1) {
            UTest.check(!infos.get(0).unique(), "still non-unique");
            UTest.check(infos.get(0).fields().get(0).equals("name"),
                    "field = name");
        }
        UTest.eq(users.count(), 1, "one row imported");
        rm(src);
    }
}
