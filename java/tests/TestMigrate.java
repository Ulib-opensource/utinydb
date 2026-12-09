/**
 * TestMigrate — migrations
 * (python tests/test_migration_format.py — TestMigrations + version
 * persistence). The file-format / _id policy tests of that file live
 * in TestFormat / TestPersistence / TestJsonl.
 */
import utinydb.Database;
import utinydb.Doc;
import utinydb.MigrationException;
import utinydb.OpenOptions;

import java.nio.file.Files;
import java.nio.file.Path;
import java.util.function.Consumer;

public final class TestMigrate {

    private TestMigrate() {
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

    /* one-shot: add migrated=1 to every doc of every collection */
    private static void migAddFlag(Database db) {
        for (int i = 0; i < db.collectionCount(); i++) {
            for (Doc d : db.collectionAt(i).findAll()) {
                d.setInt("migrated", 1);
            }
        }
    }

    private static void migStep2(Database db) {
        for (int i = 0; i < db.collectionCount(); i++) {
            for (Doc d : db.collectionAt(i).findAll()) {
                d.setInt("step", 2);
            }
        }
    }

    private static void migStep3(Database db) {
        for (int i = 0; i < db.collectionCount(); i++) {
            for (Doc d : db.collectionAt(i).findAll()) {
                d.setInt("step", 3);
            }
        }
    }

    private static void migNoop(Database db) {
        /* keep */
    }

    private static boolean throwsMigration(Runnable r) {
        try {
            r.run();
            return false;
        } catch (MigrationException e) {
            return true;
        }
    }

    public static void testVersionProperty() {
        Database.clearMigrations();
        Database db = Database.memory();
        UTest.eq(db.version(), 1, "live version");
        UTest.eq(Database.FORMAT_VERSION, 1, "FORMAT_VERSION");
    }

    public static void testOneShot() {
        Database.clearMigrations();
        Database db = Database.memory();
        Doc a = new Doc();
        a.setStr("name", "A");
        db.collection("users").insert(a);

        UTest.eq(db.migrate(2, TestMigrate::migAddFlag), 2, "migrate returns 2");
        UTest.eq(db.version(), 2, "version bumped");
        Doc got = db.collection("users").find(new Doc()).get(0);
        UTest.eq(got.getInt("migrated"), 1, "doc migrated");
    }

    public static void testRegisteredChain() {
        Database.clearMigrations();
        Database db = Database.memory();
        Doc a = new Doc();
        a.setStr("name", "A");
        db.collection("users").insert(a);

        Database.registerMigration(1, 2, TestMigrate::migStep2);
        Database.registerMigration(2, 3, TestMigrate::migStep3);
        UTest.eq(db.migrate(3), 3, "chain reaches 3");
        UTest.eq(db.version(), 3, "version 3");
        Doc got = db.collection("users").find(new Doc()).get(0);
        UTest.eq(got.getInt("step"), 3, "last step applied");
        Database.clearMigrations();       // test isolation
    }

    public static void testDownwardsRejected() {
        Database.clearMigrations();
        Database db = Database.memory();
        UTest.check(throwsMigration(() -> db.migrate(0, TestMigrate::migNoop)),
                    "downwards throws");
        UTest.eq(db.version(), 1, "unchanged");
    }

    public static void testMissingLink() {
        Database.clearMigrations();
        Database db = Database.memory();
        UTest.check(throwsMigration(() -> db.migrate(5)),
                    "missing link throws");
        UTest.eq(db.version(), 1, "unchanged");
    }

    public static void testAutoOnOpen() throws Exception {
        Database.clearMigrations();
        String path = "/tmp/utinydb_test_mig_java_auto.json";
        rm(path);

        {
            Database db = Database.open(path);
            UTest.check(db != null, "open create");
            Doc a = new Doc();
            a.setStr("name", "A");
            db.collection("users").insert(a);
            UTest.check(db.save(), "saved");
        }

        Database.registerMigration(1, 2, TestMigrate::migAddFlag);
        OpenOptions opts = new OpenOptions();
        opts.autoMigrate = true;
        Database db2 = Database.open(path, opts);
        UTest.check(db2 != null, "open with autoMigrate");
        if (db2 != null) {
            UTest.eq(db2.version(), 2, "auto-migrated to 2");
            Doc got = db2.collection("users").find(new Doc()).get(0);
            UTest.eq(got.getInt("migrated"), 1, "doc migrated");
        }
        Database.clearMigrations();
        rm(path);
    }

    public static void testPersistsVersion() throws Exception {
        Database.clearMigrations();
        String path = "/tmp/utinydb_test_mig_java_persist.json";
        rm(path);

        {
            Database db = Database.open(path);
            UTest.check(db != null, "open create");
            Doc a = new Doc();
            a.setStr("name", "A");
            db.collection("users").insert(a);
            UTest.eq(db.migrate(2, TestMigrate::migNoop), 2, "migrated");
            db.close();                  // dirty save writes version 2
        }

        String json = read(path);
        UTest.check(json.contains("\"version\": 2"), "version persisted");
        rm(path);
    }
}
