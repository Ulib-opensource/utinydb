import utinydb.Database;
import utinydb.Doc;
import utinydb.OpenOptions;
import utinydb.StorageException;

import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.charset.StandardCharsets;

/** Storage observability + file lock (python tests/test_storage_backends.py:
 * TestPluggableStorage memory/pretty, TestFileLock, TestExternalModification).
 * Codec/caching/custom-backend tests follow with their feature commits;
 * atomic-write + corrupt-file policy already live in testPersistence /
 * testFormat. Tests do not access package-private members. */
public class TestStorage {

    public static void stMemorySize() {
        Database db = Database.memory();
        Doc a = new Doc();
        a.setStr("name", "Alice");
        db.collection("users").insert(a);
        UTest.check(db.size() == 0, "no backing file");
        db.close();
    }

    public static void stJsonPrettyOff() throws Exception {
        Path path = Path.of("/tmp/utinydb_test_st_min.json");
        Files.deleteIfExists(path);
        OpenOptions opts = new OpenOptions();
        opts.pretty = false;
        Database db = Database.open(path.toString(), opts);
        UTest.check(db != null, "open");
        if (db != null) {
            Doc a = new Doc();
            a.setStr("name", "Alice");
            db.collection("users").insert(a);
            UTest.check(db.save(), "save");
        }
        String raw = Files.readString(path);
        UTest.check(!raw.isEmpty(), "file written");
        UTest.check(raw.indexOf('\n') < 0, "minified");
        db.close();
        Files.deleteIfExists(path);
    }

    public static void stFileLockExclusive() throws Exception {
        Path path = Path.of("/tmp/utinydb_test_st_lock.json");
        Files.deleteIfExists(path);
        Files.deleteIfExists(Path.of(path + ".lock"));
        OpenOptions opts = new OpenOptions();
        opts.fileLock = true;

        Database a = Database.open(path.toString(), opts);
        UTest.check(a != null, "first opener");

        /* second exclusive opener must fail (python StorageError) */
        boolean threw = false;
        try {
            Database b = Database.open(path.toString(), opts);
            if (b != null) b.close();
        } catch (StorageException e) {
            threw = true;
        }
        UTest.check(threw, "second opener throws StorageException");

        a.close();   /* releases the lock */
        Database c = Database.open(path.toString(), opts);
        UTest.check(c != null, "reopen after close");
        if (c != null) c.close();
        Files.deleteIfExists(path);
        Files.deleteIfExists(Path.of(path + ".lock"));
    }

    public static void stNoLockByDefault() throws Exception {
        Path path = Path.of("/tmp/utinydb_test_st_nolock.json");
        Files.deleteIfExists(path);
        Database a = Database.open(path.toString());
        UTest.check(a != null, "first opener");
        Database b = Database.open(path.toString());   /* no error */
        UTest.check(b != null, "second opener without lock");
        if (a != null) a.close();
        if (b != null) b.close();
        Files.deleteIfExists(path);
    }

    public static void stLockReleasedOnClose() throws Exception {
        Path path = Path.of("/tmp/utinydb_test_st_rel.json");
        Files.deleteIfExists(path);
        Files.deleteIfExists(Path.of(path + ".lock"));
        OpenOptions opts = new OpenOptions();
        opts.fileLock = true;
        {
            Database a = Database.open(path.toString(), opts);
            UTest.check(a != null, "open");
            if (a != null) {
                Doc d = new Doc();
                d.setStr("a", "1");
                a.collection("t").insert(d);
            }
            if (a != null) a.close();   /* releases the lock */
        }
        Database c = Database.open(path.toString(), opts);
        UTest.check(c != null, "reopen after close");
        if (c != null) c.close();
        Files.deleteIfExists(path);
        Files.deleteIfExists(Path.of(path + ".lock"));
    }

    public static void stExternalFalseAfterSave() throws Exception {
        Path path = Path.of("/tmp/utinydb_test_st_ext1.json");
        Files.deleteIfExists(path);
        Database db = Database.open(path.toString());
        UTest.check(db != null, "open");
        if (db != null) {
            Doc a = new Doc();
            a.setStr("name", "Alice");
            db.collection("users").insert(a);   /* auto-save stamps */
            UTest.check(!db.changedExternally(), "no external change");
        }
        if (db != null) db.close();
        Files.deleteIfExists(path);
    }

    public static void stExternalDetectsAndReload() throws Exception {
        Path path = Path.of("/tmp/utinydb_test_st_ext2.json");
        Files.deleteIfExists(path);
        Database db = Database.open(path.toString());
        UTest.check(db != null, "open");
        if (db != null) {
            Doc a = new Doc();
            a.setStr("name", "Alice");
            db.collection("users").insert(a);
            UTest.check(!db.changedExternally(), "no external change yet");

            /* external edit: a SECOND writer appends a row */
            Database ext = Database.open(path.toString());
            UTest.check(ext != null, "second writer");
            if (ext != null) {
                Doc m = new Doc();
                m.setStr("name", "Manual");
                ext.collection("users").insert(m);
                ext.close();
            }

            UTest.check(db.changedExternally(), "detected");
            UTest.check(db.reload(), "reload");
            UTest.check(db.collection("users").count() == 2, "two rows");
            UTest.check(!db.changedExternally(), "stamp refreshed");
            db.close();
        }
        Files.deleteIfExists(path);
    }
}
