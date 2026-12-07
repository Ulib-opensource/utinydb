import utinydb.Database;
import utinydb.Doc;
import utinydb.OpenOptions;

import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.Paths;

/** Persistence: save/reload, atomicity, batch, backup, read-only, compact. */
public final class TestPersistence {

    private static String read(Path p) throws IOException {
        return new String(Files.readAllBytes(p), StandardCharsets.UTF_8);
    }

    private static void delete(Path... paths) {
        for (Path p : paths) {
            try {
                Files.deleteIfExists(p);
            } catch (IOException ignored) {
            }
        }
    }

    static void testSaveAndReload() throws IOException {
        Path path = Paths.get("/tmp/utinydb_java_test_save.json");
        delete(path);
        {
            Database db = Database.open(path.toString());
            UTest.notNull(db, "open ok");
            Doc d = new Doc();
            d.setStr("name", "Alice");
            db.collection("users").insert(d);
            UTest.check(db.save(), "save ok");
            UTest.check(!db.isDirty(), "clean after save");
        }
        {
            Database db = Database.open(path.toString());
            UTest.notNull(db, "reopen ok");
            UTest.eq(db.collection("users").count(), 1, "persisted count");
            UTest.eqObj(db.collection("users").get(1).getStr("name"), "Alice", "persisted data");
            db.close();
        }
        delete(path);
    }

    static void testAutoSave() throws IOException {
        Path path = Paths.get("test_autosave.json");
        delete(path);
        {
            Database db = Database.open(path.toString());
            Doc d = new Doc();
            d.setStr("v", "immediate");
            db.collection("c").insert(d);
            UTest.check(!db.isDirty(), "auto-save flushed immediately");
            UTest.check(Files.exists(path), "file written without explicit save");
            db.close();
        }
        UTest.check(read(path).contains("immediate"), "content on disk");
        {
            Database db = Database.open(path.toString());
            UTest.eq(db.collection("c").count(), 1, "roundtrip");
            db.close();
        }
        delete(path);
    }

    static void testExport() throws IOException {
        Path src = Paths.get("test_export_src.json");
        Path dst = Paths.get("test_export_dst.json");
        delete(src, dst);
        Database db = Database.open(src.toString());
        Doc d = new Doc();
        d.setStr("v", "x");
        db.collection("c").insert(d);
        UTest.check(db.exportTo(dst.toString()), "exportTo ok");
        UTest.check(Files.exists(dst), "export file exists");
        Database db2 = Database.open(dst.toString());
        UTest.eq(db2.collection("c").count(), 1, "export readable");
        db2.close();
        db.close();
        delete(src, dst);
    }

    static void testReload() throws IOException {
        Path path = Paths.get("test_reload.json");
        delete(path);
        Database db = Database.open(path.toString());
        Doc d = new Doc();
        d.setStr("v", "one");
        db.collection("c").insert(d);
        UTest.check(db.save(), "seed save");

        // simulate an external writer
        String external = "{\"_meta\":{\"version\":1},\"c\":[{\"_id\":1,\"v\":\"two\"},"
                + "{\"_id\":2,\"v\":\"three\"}]}";
        Files.write(path, external.getBytes(StandardCharsets.UTF_8));

        UTest.check(db.reload(), "reload ok");
        UTest.eq(db.collection("c").count(), 2, "sees external change");
        UTest.eqObj(db.collection("c").get(2).getStr("v"), "three", "external doc");
        db.close();
        delete(path);
    }

    static void testInMemory() {
        Database db = Database.memory();
        UTest.notNull(db, "memory ok");
        Doc d = new Doc();
        d.setStr("v", "x");
        db.collection("c").insert(d);
        UTest.check(db.save(), "memory save -> true");
        UTest.check(db.reload(), "memory reload -> true");
        UTest.check(db.compact(), "memory compact -> true");
        // export always writes to the given target, even from a memory db
        Path exp = Paths.get("memory_export.json");
        delete(exp);
        UTest.check(db.exportTo(exp.toString()), "memory export -> true");
        UTest.check(Files.exists(exp), "export writes the target file");
        delete(exp);
        UTest.eq(db.collection("c").count(), 1, "data kept");
        db.close();
    }

    static void testJsonSpecialChars() throws IOException {
        Path path = Paths.get("test_special.json");
        delete(path);
        Database db = Database.open(path.toString());
        Doc d = new Doc();
        d.setStr("q", "quote \" backslash \\ newline \n tab \t");
        d.setStr("u", "café ✓ 🌍");
        db.collection("c").insert(d);
        UTest.check(db.save(), "save");
        db.close();

        Database db2 = Database.open(path.toString());
        Doc back = db2.collection("c").get(1);
        UTest.eqObj(back.getStr("q"), "quote \" backslash \\ newline \n tab \t", "escaped roundtrip");
        UTest.eqObj(back.getStr("u"), "café ✓ 🌍", "unicode roundtrip");
        db2.close();
        delete(path);
    }

    static void testNullValues() throws IOException {
        Path path = Paths.get("test_nulls.json");
        delete(path);
        Database db = Database.open(path.toString());
        Doc d = new Doc();
        d.setStr("s", "x");
        d.setNull("n");
        db.collection("c").insert(d);
        UTest.check(db.save(), "save");
        db.close();

        Database db2 = Database.open(path.toString());
        Doc back = db2.collection("c").get(1);
        UTest.check(back.has("n"), "null field present after reload");
        UTest.eq(back.getType("n").ordinal(), utinydb.ValType.NULL.ordinal(), "still null type");
        UTest.isNull(back.getStr("n"), "null value reads as null");
        db2.close();
        delete(path);
    }

    static void testSaveReloadStatus() throws IOException {
        Path path = Paths.get("test_status.json");
        delete(path);
        {
            Database db = Database.open(path.toString());
            UTest.notNull(db, "open ok");
            Doc d = new Doc();
            d.setStr("name", "x");
            db.collection("c").insert(d);
            UTest.check(db.save(), "save ok -> true");
            UTest.check(db.reload(), "reload valid file -> true");
            db.close();
        }
        // invalid content: reload -> false + predictable empty state
        Files.write(path, "{ this is not json".getBytes(StandardCharsets.UTF_8));
        {
            Database db = Database.open(path.toString());
            UTest.notNull(db, "open on invalid file still works");
            UTest.eq(db.collectionCount(), 0, "invalid content -> empty db");
            UTest.check(!db.reload(), "reload invalid -> false");
            UTest.eq(db.collectionCount(), 0, "still empty after failed reload");
            UTest.check(db.save(), "save after failure works");
            db.close();
        }
        delete(path);
    }

    static void testOpenUnusablePath() throws IOException {
        // a directory is not a database file
        Path dir = Paths.get("test_not_a_file");
        Files.createDirectories(dir);
        UTest.isNull(Database.open(dir.toString()), "directory -> null");
        Files.delete(dir);

        // missing parent directory -> null
        UTest.isNull(Database.open("no_such_dir/data.json"), "missing parent -> null");

        // oversize file guard via OpenOptions
        Path big = Paths.get("test_big.json");
        StringBuilder sb = new StringBuilder();
        for (int i = 0; i < 1000; i++) sb.append('x');
        Files.write(big, sb.toString().getBytes(StandardCharsets.UTF_8));
        OpenOptions ro = new OpenOptions().maxFileBytes(100);
        UTest.isNull(Database.open(big.toString(), ro), "oversize -> null");
        Files.delete(big);
    }

    static void testReadOnly() throws IOException {
        Path path = Paths.get("test_ro.json");
        delete(path);
        {
            Database db = Database.open(path.toString());
            Doc d = new Doc();
            d.setStr("name", "x");
            db.collection("c").insert(d);
            UTest.check(db.save(), "seed save");
            db.close();
        }
        OpenOptions opts = new OpenOptions().readOnly(true);
        Database db = Database.open(path.toString(), opts);
        UTest.notNull(db, "read-only open ok");
        UTest.check(db.isReadOnly(), "flag set");
        UTest.check(db.reload(), "read-only reload ok");
        UTest.check(!db.save(), "read-only save -> false");
        UTest.check(!db.lastSaveOk(), "lastSaveOk false");
        UTest.check(!db.compact(), "read-only compact -> false");
        // in-memory edits still work, they just never hit the disk
        Doc d2 = new Doc();
        d2.setStr("name", "y");
        db.collection("c").insert(d2);
        UTest.check(db.isDirty(), "edit marks dirty");
        db.close();   // skips save in read-only mode
        String content = read(path);
        UTest.check(!content.contains("\"y\""), "read-only db never wrote the disk");
        delete(path);
    }

    static void testBackup() throws IOException {
        Path path = Paths.get("test_bak.json");
        Path bak = Paths.get("test_bak.json.bak");
        delete(path, bak);

        OpenOptions opts = new OpenOptions().backup(true);
        {
            Database db = Database.open(path.toString(), opts);
            Doc d = new Doc();
            d.setStr("v", "first");
            db.collection("c").insert(d);   // auto-save creates the file
            UTest.check(Files.exists(path), "file written");
            UTest.check(!Files.exists(bak), "no bak before the first overwrite");
            Doc d2 = new Doc();
            d2.setStr("v", "second");
            db.collection("c").insert(d2);  // auto-save overwrites -> bak
            UTest.check(Files.exists(bak), ".bak exists after overwrite");
            db.close();
        }
        // .bak holds the PREVIOUS content (one save behind)
        String bakContent = read(bak);
        UTest.check(bakContent.contains("first"), "bak has old content");
        UTest.check(!bakContent.contains("second"), "bak is not current");
        delete(path, bak);
    }

    static void testBatchSingleSave() throws IOException {
        Path path = Paths.get("test_batch.json");
        delete(path);
        {
            Database db = Database.open(path.toString());
            Doc d = new Doc();
            d.setStr("v", "seed");
            db.collection("c").insert(d);
            UTest.check(db.save(), "seed saved");

            // auto_save is ON, but a batch defers the write until endBatch
            db.beginBatch();
            Doc a = new Doc();
            a.setStr("v", "a");
            Doc b = new Doc();
            b.setStr("v", "b");
            db.collection("c").insert(a);
            db.collection("c").insert(b);
            UTest.check(!read(path).contains("\"a\""), "no write while batch is open");
            UTest.check(db.endBatch(), "endBatch flushes");
            String content = read(path);
            UTest.check(content.contains("\"a\""), "batch written");
            UTest.check(content.contains("\"b\""), "batch written 2");
            UTest.check(!db.isDirty(), "clean after endBatch");

            // insertMany with auto_save: one logical save, ids returned
            java.util.List<Doc> many = new java.util.ArrayList<>();
            for (int i = 0; i < 5; i++) many.add(new Doc());
            java.util.List<Long> ids = db.collection("c").insertMany(many);
            UTest.eq(ids.size(), 5, "insertMany ids");
            UTest.check(!db.isDirty(), "insertMany flushed");
            db.close();
        }
        delete(path);
    }

    static void testAutoSaveOffCloseFlush() throws IOException {
        Path path = Paths.get("test_asoff.json");
        delete(path);
        {
            OpenOptions opts = new OpenOptions().autoSave(false);
            Database db = Database.open(path.toString(), opts);
            UTest.notNull(db, "open");
            Doc d = new Doc();
            d.setStr("v", "late");
            db.collection("c").insert(d);
            UTest.check(db.isDirty(), "dirty while auto-save off");
            UTest.check(!Files.exists(path), "nothing written yet");
            db.close();   // flushes pending changes (like the C++ dtor)
        }
        UTest.check(Files.exists(path), "close wrote the pending change");
        UTest.check(read(path).contains("late"), "close content ok");
        delete(path);
    }

    static void testCompact() throws IOException {
        Path path = Paths.get("test_compact.json");
        delete(path);
        Database db = Database.open(path.toString());
        for (int i = 0; i < 3; i++) {
            Doc d = new Doc();
            d.setStr("pad", "x".repeat(50));
            db.collection("c").insert(d);
        }
        UTest.check(db.save(), "save (pretty)");
        UTest.check(read(path).contains("\n"), "pretty has newlines");
        UTest.check(db.compact(), "compact ok");
        UTest.check(!db.isDirty(), "compact clears dirty");
        UTest.check(db.lastSaveOk(), "compact status");
        String content = read(path);
        UTest.check(!content.contains("\n"), "compact = no newlines");
        UTest.check(db.reload(), "reload after compact");
        UTest.eq(db.collection("c").count(), 3, "data intact");
        db.close();
        delete(path);
    }

    static void testSaveErrors() throws IOException {
        Database db = Database.memory();
        Doc d = new Doc();
        d.setStr("v", "x");
        db.collection("c").insert(d);

        UTest.check(!db.exportTo("no_such_dir/out.json"), "export bad dir -> false");
        UTest.check(db.exportTo("test_export_ok.json"), "export ok -> true");
        delete(Paths.get("test_export_ok.json"));
        db.close();
    }
}
