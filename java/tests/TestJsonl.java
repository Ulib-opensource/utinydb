/**
 * TestJsonl — JSONL roundtrip + Database.importFrom
 * (python to_jsonl / from_jsonl / import_from parity).
 */
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.LinkedHashMap;
import java.util.Map;

import utinydb.Collection;
import utinydb.Database;
import utinydb.Doc;
import utinydb.ImportMode;

public final class TestJsonl {

    private TestJsonl() {
    }

    private static void writeText(String path, String text)
            throws Exception {
        Files.writeString(Path.of(path), text, StandardCharsets.UTF_8);
    }

    private static int countLines(String path) throws Exception {
        String all = Files.readString(Path.of(path));
        int lines = 0;
        for (int i = 0; i < all.length(); i++)
            if (all.charAt(i) == '\n') lines++;
        if (!all.isEmpty() && all.charAt(all.length() - 1) != '\n')
            lines++;
        return lines;
    }

    public static void testJsonlRoundtrip() throws Exception {
        Database db = Database.memory();
        Collection col = db.collection("users");

        Doc a = new Doc();
        a.setInt("age", 33);
        a.setStr("name", "alice");
        Map<String, Object> meta = new LinkedHashMap<>();
        meta.put("visits", 7L);
        a.setValue("meta", meta);
        col.insert(a);
        Doc b = new Doc();
        b.setBool("active", true);
        col.insert(b);

        String path = "tmp_jsonl_roundtrip.jsonl";
        UTest.check(col.toJsonl(path), "toJsonl");
        UTest.eq(countLines(path), 2, "one line per doc");

        col.clear();
        UTest.eq(col.docCount(), 0, "cleared");

        int n = col.fromJsonl(path, ImportMode.MERGE, true);
        UTest.eq(n, 2, "2 rows processed");
        UTest.eq(col.docCount(), 2, "docs restored");

        Doc got = col.get(1);
        UTest.check(got != null, "id 1 present");
        if (got != null) {
            UTest.eq(got.getInt("age"), 33, "age kept");
            UTest.eqObj(got.getStr("name"), "alice", "name kept");
            Object m = got.fields().get("meta");
            UTest.check(m instanceof Map &&
                            Long.valueOf(7L).equals(
                                    ((Map<?, ?>) m).get("visits")),
                    "nested value kept");
        }
        Doc got2 = col.get(2);
        UTest.check(got2 != null && got2.getBool("active"),
                "id 2 kept");

        Files.deleteIfExists(Path.of(path));
    }

    public static void testJsonlModes() throws Exception {
        String path = "tmp_jsonl_modes.jsonl";
        writeText(path, "{\"_id\": 1, \"x\": 10}\n"
                + "{\"_id\": 2, \"x\": 20}\n");

        Database db = Database.memory();
        Collection col = db.collection("t");
        Doc seed = new Doc();
        seed.setInt("x", 999);
        col.insert(seed);                    // gets _id 1
        UTest.check(col.get(1) != null, "seed has id 1");

        // merge: existing id 1 kept, missing id 2 inserted
        int n = col.fromJsonl(path, ImportMode.MERGE, true);
        UTest.eq(n, 2, "merge processes both rows");
        UTest.eq(col.docCount(), 2,
                "merge keeps existing + inserts new");
        UTest.eq(col.get(1).getInt("x"), 999, "merge keeps x");
        UTest.eq(col.get(2).getInt("x"), 20,
                "merge inserts missing id");

        // upsert: id 1 updated in place
        n = col.fromJsonl(path, ImportMode.UPSERT, true);
        UTest.eq(n, 2, "upsert processes both rows");
        UTest.eq(col.docCount(), 2, "upsert does not duplicate");
        UTest.eq(col.get(1).getInt("x"), 10, "upsert updates");
        UTest.eq(col.get(2).getInt("x"), 20, "upsert keeps id 2");

        // replace: clears first
        Doc extra = new Doc();
        extra.setInt("x", 12345);
        col.insert(extra);
        UTest.eq(col.docCount(), 3, "extra doc added");
        n = col.fromJsonl(path, ImportMode.REPLACE, true);
        UTest.eq(n, 2, "replace processes rows");
        UTest.eq(col.docCount(), 2, "replace cleared target");
        UTest.eq(col.get(1).getInt("x"), 10, "replace reloaded rows");

        // invalid mode
        n = col.fromJsonl(path, null, true);
        UTest.eq(n, -1, "null mode rejected");

        Files.deleteIfExists(Path.of(path));
    }

    public static void testJsonlErrors() throws Exception {
        Database db = Database.memory();
        Collection col = db.collection("t");

        int n = col.fromJsonl("tmp_jsonl_does_not_exist.jsonl",
                ImportMode.MERGE, true);
        UTest.eq(n, -1, "missing file rejected");

        String bad = "tmp_jsonl_bad.jsonl";
        writeText(bad, "{\"_id\": 1, \"ok\": true}\n{not json}\n");
        n = col.fromJsonl(bad, ImportMode.MERGE, true);
        UTest.eq(n, -1, "bad line rejected");
        UTest.eq(col.docCount(), 0, "atomic: nothing applied");
        Files.deleteIfExists(Path.of(bad));

        String arr = "tmp_jsonl_arr.jsonl";
        writeText(arr, "[1, 2, 3]\n");
        n = col.fromJsonl(arr, ImportMode.MERGE, true);
        UTest.eq(n, -1, "array line rejected");
        Files.deleteIfExists(Path.of(arr));

        String blank = "tmp_jsonl_blank.jsonl";
        writeText(blank, "\n\n{\"_id\": 5, \"v\": 1}\n\n  \n");
        n = col.fromJsonl(blank, ImportMode.MERGE, true);
        UTest.eq(n, 1, "blank lines skipped");
        UTest.eq(col.docCount(), 1, "row imported");
        UTest.check(col.get(5) != null, "given id 5 kept");
        Files.deleteIfExists(Path.of(blank));
    }

    public static void testJsonlPreserveId() throws Exception {
        Database db = Database.memory();
        Collection col = db.collection("t");

        String path = "tmp_jsonl_ids.jsonl";
        writeText(path, "{\"_id\": 42, \"v\": \"kept\"}\n"
                + "{\"_id\": 0, \"v\": \"auto\"}\n"
                + "{\"v\": \"none\"}\n");

        int n = col.fromJsonl(path, ImportMode.MERGE, true);
        UTest.eq(n, 3, "3 rows processed");
        UTest.eq(col.docCount(), 3, "3 docs");
        UTest.check(col.get(42) != null, "given id 42 kept");
        // rows 2 and 3 have no valid id -> auto 43, 44 then next = 45
        UTest.check(col.get(1) == null, "no doc with id 1");
        UTest.eq(col.get(44).getId(), 44, "auto ids continue past 42");
        UTest.eq(col.peekNextId(), 45, "next_id past every used id");

        Doc fresh = new Doc();
        fresh.setStr("v", "fresh");
        col.insert(fresh);
        UTest.eq(col.get(45).getId(), 45, "auto id follows 44");

        // preserveId = false regenerates every id
        Collection col2 = db.collection("t2");
        n = col2.fromJsonl(path, ImportMode.MERGE, false);
        UTest.eq(n, 3, "3 rows (no preserve)");
        UTest.check(col2.get(42) == null, "given id ignored");
        UTest.eq(col2.get(1).getId(), 1, "auto id 1");
        UTest.eq(col2.get(3).getId(), 3, "auto id 3");

        Files.deleteIfExists(Path.of(path));
    }

    public static void testImportFrom() throws Exception {
        // build the incoming file with two tables
        String path = "tmp_import_from.json";
        Files.deleteIfExists(Path.of(path));
        try (Database src = Database.open(path)) {
            Collection users = src.collection("users");
            Doc u1 = new Doc();
            u1.setInt("age", 30);
            u1.setStr("name", "new-alice");
            users.insert(u1);
            Doc u2 = new Doc();
            u2.setInt("age", 40);
            users.insert(u2);
            Collection logs = src.collection("logs");
            Doc lg = new Doc();
            lg.setStr("event", "open");
            logs.insert(lg);
            UTest.check(src.save(), "save source db");
        }

        Database db = Database.memory();
        Collection local = db.collection("keepme");
        Collection users = db.collection("users");
        Doc old = new Doc();
        old.setInt("age", 1);              // _id 1, must survive merge
        users.insert(old);
        Doc extra = new Doc();
        extra.setStr("k", "v");
        local.insert(extra);

        // --- merge ---
        UTest.check(db.importFrom(path, ImportMode.MERGE),
                "import merge");
        UTest.eq(users.docCount(), 2, "merge added missing row");
        UTest.eq(users.get(1).getInt("age"), 1, "merge keeps existing");
        UTest.eq(users.get(2).getInt("age"), 40, "merge inserts new");
        UTest.eq(local.docCount(), 1, "unrelated table untouched");
        UTest.eq(db.collection("logs").docCount(), 1,
                "new table created");

        // --- upsert ---
        UTest.check(db.importFrom(path, ImportMode.UPSERT),
                "import upsert");
        UTest.eq(users.get(1).getInt("age"), 30,
                "upsert updates existing");
        UTest.eq(users.docCount(), 2, "upsert does not duplicate");
        UTest.eq(local.docCount(), 1, "keepme still untouched");

        // --- replace: local tables are gone (drop invalidates the
        // references -> re-fetch through collection()) ---
        UTest.check(db.importFrom(path, ImportMode.REPLACE),
                "import replace");
        Collection keep2 = db.collection("keepme");
        Collection users2 = db.collection("users");
        Collection logs2 = db.collection("logs");
        UTest.eq(keep2.docCount(), 0, "replace clears unrelated");
        UTest.eq(users2.docCount(), 2, "replace loads exactly source");
        UTest.eq(logs2.docCount(), 1, "logs reloaded");
        UTest.eq(users2.get(1).getInt("age"), 30,
                "replace loaded fresh rows");

        // --- errors ---
        UTest.check(!db.importFrom("tmp_import_missing.json",
                ImportMode.MERGE), "missing file rejected");
        UTest.check(!db.importFrom(path, null), "null mode rejected");
        String bad = "tmp_import_bad.json";
        writeText(bad, "{ not json");
        UTest.check(!db.importFrom(bad, ImportMode.MERGE),
                "bad file rejected");
        Files.deleteIfExists(Path.of(bad));

        Files.deleteIfExists(Path.of(path));
    }
}
