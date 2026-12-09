/**
 * TestTx — transactions
 * (python tests/test_transactions_extended.py port).
 *
 * Nested join, exception rollback, write-failure rollback (read-only
 * open = the failing-save seam), double commit/rollback rejection,
 * commit persistence, rollback leaving the file untouched. The
 * python thread test maps to the documented lock serialization.
 */
import utinydb.Collection;
import utinydb.Database;
import utinydb.Doc;
import utinydb.OpenOptions;
import utinydb.Transaction;
import utinydb.TransactionException;

import java.nio.file.Files;
import java.nio.file.Path;

public final class TestTx {

    private TestTx() {
    }

    private static void rm(String path) {
        try {
            Files.deleteIfExists(Path.of(path));
        } catch (Exception e) {
            /* best effort */
        }
    }

    /** memory db with users/Alice (python fixture) */
    private static Database seed() {
        Database db = Database.memory();
        Collection users = db.collection("users");
        Doc a = new Doc();
        a.setStr("name", "Alice");
        a.setInt("age", 25);
        users.insert(a);
        return db;
    }

    private static int countNamed(Database db, String name) {
        Collection col = db.collection("users");
        Doc cond = new Doc();
        cond.setStr("name", name);
        return col.find(cond).size();
    }

    private static boolean throwsTx(Runnable r) {
        try {
            r.run();
            return false;
        } catch (TransactionException e) {
            return true;
        }
    }

    public static void testNestedSharesOuterCommit() {
        Database db = seed();
        Transaction outer = db.begin();
        {
            Transaction inner = db.begin();
            UTest.check(inner.nested(), "inner is nested");
            Doc d = new Doc();
            d.setStr("name", "Inner");
            inner.collection("users").insert(d);
            inner.close();              // join no-op
        }
        outer.commit();
        outer.close();                  // committed: no-op
        UTest.eq(db.collection("users").count(), 2, "Alice + Inner");
    }

    public static void testNestedRollbackDiscardsEverything() {
        Database db = seed();
        boolean ok = true;
        try {
            Transaction outer = db.begin();
            Doc d1 = new Doc();
            d1.setStr("name", "Outer");
            outer.collection("users").insert(d1);
            Transaction inner = db.begin();
            UTest.check(inner.nested(), "inner is nested");
            Doc d2 = new Doc();
            d2.setStr("name", "Inner");
            inner.collection("users").insert(d2);
            /* simulated exception: inner rollback = join no-op,
             * outer rollback discards everything (python __exit__) */
            inner.rollback();
            inner.close();
            outer.rollback();
            outer.close();
        } catch (RuntimeException e) {
            ok = false;
        }
        UTest.check(ok, "no unexpected exception");
        UTest.eq(db.collection("users").count(), 1, "only Alice");
    }

    public static void testNestedHandleWritesToOuter() {
        Database db = seed();
        Transaction outer = db.begin();
        {
            Transaction inner = db.begin();
            Doc d = new Doc();
            d.setStr("name", "Via nested handle");
            inner.collection("users").insert(d);
            inner.close();
        }
        outer.commit();
        outer.close();
        UTest.eq(countNamed(db, "Via nested handle"), 1, "written via inner");
    }

    public static void testCommitFailureRestoresState() throws Exception {
        String path = "/tmp/utinydb_test_tx_java_fail.json";
        rm(path);

        // seed the file
        {
            Database db = Database.open(path);
            UTest.check(db != null, "open create");
            Doc a = new Doc();
            a.setStr("name", "Alice");
            db.collection("users").insert(a);
            UTest.check(db.save(), "seed saved");
        }

        // reopen READ-ONLY: the commit's save is the failing write
        OpenOptions opts = new OpenOptions();
        opts.readOnly = true;
        Database db = Database.open(path, opts);
        UTest.check(db != null, "open read-only");
        UTest.check(throwsTx(() -> {
            Transaction tx = db.begin();
            Doc c = new Doc();
            c.setStr("name", "Charlie");
            tx.collection("users").insert(c);
            tx.commit();
        }), "commit fails on read-only");
        UTest.check(!db.inTransaction(), "depth reset");
        UTest.eq(countNamed(db, "Alice"), 1, "Alice survives");
        UTest.eq(countNamed(db, "Charlie"), 0, "Charlie discarded");
        UTest.eq(db.collection("users").count(), 1, "one doc");
        rm(path);
    }

    public static void testDoubleCommitRejected() {
        Database db = seed();
        Transaction tx = db.begin();
        Doc d = new Doc();
        d.setStr("name", "X");
        tx.collection("users").insert(d);
        tx.commit();
        UTest.check(throwsTx(tx::commit), "second commit throws");
        tx.close();
    }

    public static void testCommitAfterRollbackRejected() {
        Database db = seed();
        Transaction tx = db.begin();
        Doc d = new Doc();
        d.setStr("name", "X");
        tx.collection("users").insert(d);
        tx.rollback();
        UTest.check(throwsTx(tx::commit), "commit after rollback throws");
        tx.close();
    }

    public static void testCommitIsSaved() throws Exception {
        String path = "/tmp/utinydb_test_tx_java_save.json";
        rm(path);

        {
            Database db = Database.open(path);
            UTest.check(db != null, "open create");
            Doc a = new Doc();
            a.setStr("name", "Alice");
            db.collection("users").insert(a);
            Transaction tx = db.begin();
            Doc c = new Doc();
            c.setStr("name", "Committed");
            tx.collection("users").insert(c);
            tx.commit();
            tx.close();
        }

        Database db2 = Database.open(path);
        UTest.check(db2 != null, "reopen");
        UTest.eq(countNamed(db2, "Committed"), 1, "committed row on disk");
        rm(path);
    }

    public static void testRollbackKeepsFileUnchanged() throws Exception {
        String path = "/tmp/utinydb_test_tx_java_rollback.json";
        rm(path);

        {
            Database db = Database.open(path);
            UTest.check(db != null, "open create");
            Doc a = new Doc();
            a.setStr("name", "Alice");
            db.collection("users").insert(a);
            Transaction tx = db.begin();
            Doc g = new Doc();
            g.setStr("name", "Ghost");
            tx.collection("users").insert(g);
            tx.rollback();
            tx.close();
        }

        Database db2 = Database.open(path);
        UTest.check(db2 != null, "reopen");
        UTest.eq(countNamed(db2, "Ghost"), 0, "no Ghost on disk");
        UTest.eq(countNamed(db2, "Alice"), 1, "Alice on disk");
        rm(path);
    }
}
