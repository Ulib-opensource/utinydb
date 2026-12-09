import utinydb.CachingStorage;
import utinydb.Codec;
import utinydb.Database;
import utinydb.Doc;
import utinydb.FileStorage;
import utinydb.OpenOptions;
import utinydb.Storage;

import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Optional;

/** Content codecs + pluggable storage + caching middleware (python
 * tests/test_storage_backends.py: TestCodecs, TestCachingMiddleware,
 * TestPluggableStorage::custom_backend). Tests do not access
 * package-private members. */
public class TestCodecs {

    private static String read(Path p) throws Exception {
        return new String(Files.readAllBytes(p), StandardCharsets.UTF_8);
    }

    private static void clean(Path p) throws Exception {
        Files.deleteIfExists(p);
        Files.deleteIfExists(Path.of(p + ".lock"));
    }

    /* ---------- TestCodecs ---------- */

    public static void codecCompressionRoundtrip() throws Exception {
        Path path = Path.of("/tmp/utinydb_test_cc_gz.json");
        clean(path);
        OpenOptions o = new OpenOptions().codec(Codec.GZIP);
        Database db = Database.open(path.toString(), o);
        UTest.check(db != null, "open");
        if (db != null) {
            Doc a = new Doc();
            a.setStr("name", "Alice");
            db.collection("users").insert(a);
            db.close();
        }
        String raw = read(path);
        UTest.check(raw.startsWith("UTDBZ1:"), "UTDBZ1 prefix");
        Database db2 = Database.open(path.toString(), o);
        UTest.check(db2 != null, "reopen");
        if (db2 != null) {
            UTest.check(db2.collection("users").count() == 1, "count 1");
            db2.close();
        }
        clean(path);
    }

    public static void codecCompressionReadsPlain() throws Exception {
        Path path = Path.of("/tmp/utinydb_test_cc_plain.json");
        clean(path);
        {
            Database db = Database.open(path.toString());
            UTest.check(db != null, "open plain");
            if (db != null) {
                Doc a = new Doc();
                a.setStr("name", "Alice");
                db.collection("users").insert(a);
                db.close();
            }
        }
        /* plain file loads even when a codec is configured */
        OpenOptions o = new OpenOptions().codec(Codec.GZIP);
        Database db2 = Database.open(path.toString(), o);
        UTest.check(db2 != null, "reopen with codec");
        if (db2 != null) {
            UTest.check(db2.collection("users").count() == 1, "count 1");
            db2.close();
        }
        clean(path);
    }

    public static void codecEncryptionRoundtrip() throws Exception {
        Path path = Path.of("/tmp/utinydb_test_cc_enc.json");
        clean(path);
        OpenOptions o = new OpenOptions().codec(Codec.ENCRYPT).passphrase("s3cret");
        Database db = Database.open(path.toString(), o);
        UTest.check(db != null, "open");
        if (db != null) {
            Doc a = new Doc();
            a.setStr("name", "Alice");
            a.setStr("ssn", "123-45-6789");
            db.collection("users").insert(a);
            db.close();
        }
        String raw = read(path);
        UTest.check(raw.startsWith("UTDBE1:"), "UTDBE1 prefix");
        UTest.check(!raw.contains("123-45-6789"), "no plaintext");
        Database db2 = Database.open(path.toString(), o);
        UTest.check(db2 != null, "reopen");
        if (db2 != null) {
            UTest.check(db2.collection("users").count() == 1, "count 1");
            Doc q = new Doc();
            q.setStr("ssn", "123-45-6789");
            UTest.check(db2.collection("users").find(q).size() == 1, "value back");
            db2.close();
        }
        clean(path);
    }

    public static void codecEncryptionRequiresPassphrase() throws Exception {
        Path path = Path.of("/tmp/utinydb_test_cc_nopass.json");
        clean(path);
        OpenOptions o = new OpenOptions().codec(Codec.ENCRYPT);
        Database db = Database.open(path.toString(), o);
        UTest.check(db == null, "no passphrase fails the open");
        clean(path);
    }

    public static void codecRequiresFileStorage() throws Exception {
        Path path = Path.of("/tmp/utinydb_test_cc_st.json");
        clean(path);
        FileStorage file = new FileStorage(path.toString());
        OpenOptions o = new OpenOptions().codec(Codec.GZIP);
        Database db = Database.open(file, o);
        UTest.check(db == null, "codecs are file-only");
        OpenOptions plain = new OpenOptions();
        db = Database.open(file, plain);
        UTest.check(db != null, "plain storage open");
        if (db != null) db.close();
        clean(path);
    }

    /* ---------- TestPluggableStorage::custom_backend ---------- */

    static class DictBackend implements Storage {
        String payload = "";

        @Override
        public Optional<String> load() {
            return payload.isEmpty() ? Optional.empty() : Optional.of(payload);
        }

        @Override
        public boolean save(String json) {
            payload = json;
            return true;
        }
    }

    public static void customBackend() {
        DictBackend backend = new DictBackend();
        Database db = Database.open(backend, new OpenOptions());
        UTest.check(db != null, "open");
        if (db != null) {
            Doc a = new Doc();
            a.setStr("name", "Alice");
            db.collection("users").insert(a);
            db.close();   /* flush through the backend */
        }
        UTest.check(backend.payload.contains("\"users\""), "users saved");
        UTest.check(backend.payload.contains("\"_meta\""), "meta saved");
    }

    /* ---------- TestCachingMiddleware ---------- */

    public static void cacheWriteThrough() throws Exception {
        Path path = Path.of("/tmp/utinydb_test_cc_wt.json");
        clean(path);
        FileStorage file = new FileStorage(path.toString());
        CachingStorage mw = new CachingStorage(file);

        Database db = Database.open(mw, new OpenOptions());
        UTest.check(db != null, "open");
        if (db != null) {
            Doc a = new Doc();
            a.setStr("name", "Alice");
            db.collection("users").insert(a);
            db.close();   /* write-through */
        }
        /* second open with the same middleware: cache is warm */
        Database db2 = Database.open(mw, new OpenOptions());
        UTest.check(db2 != null, "reopen");
        if (db2 != null) {
            UTest.check(db2.collection("users").count() == 1, "warm count");
            db2.close();
        }
        clean(path);
    }

    public static void cacheInvalidateReread() throws Exception {
        Path path = Path.of("/tmp/utinydb_test_cc_inv.json");
        clean(path);
        FileStorage file = new FileStorage(path.toString());
        CachingStorage mw = new CachingStorage(file);

        /* missing file -> empty (python load() == {}) */
        UTest.check(mw.load().isEmpty(), "empty load");

        UTest.check(mw.save(
            "{\"users\":[{\"_id\":1,\"name\":\"A\"}],\"_meta\":{\"version\":1}}"),
            "save");
        UTest.check(mw.load().orElse("").contains("\"A\""), "cache hit A");

        mw.invalidate();

        /* external rewrite */
        Files.write(path,
            ("{\"users\":[{\"_id\":1,\"name\":\"B\"}],\"_meta\":{\"version\":1}}")
                .getBytes(StandardCharsets.UTF_8));
        UTest.check(mw.load().orElse("").contains("\"B\""), "reread B");
        clean(path);
    }

    public static void cacheUnboundRaises() {
        CachingStorage mw = new CachingStorage(null);
        /* unbound: load reports failure (python UTinyDBError) */
        UTest.check(mw.load().isEmpty(), "unbound load fails");
        UTest.check(!mw.save("{}"), "unbound save fails");
    }
}
