import utinydb.Collection;
import utinydb.Database;
import utinydb.Doc;
import utinydb.OpenOptions;

import java.nio.file.Files;
import java.nio.file.Paths;
import java.util.ArrayList;
import java.util.List;

/**
 * Bench — UTinyDB micro-benchmark (same measurements as the C/C++
 * benches): insert 1k / 10k, insert_many, find on a field, save, reload.
 *
 * Run: {@code make bench} from java/.
 */
public final class Bench {

    private static long nowUs() {
        return System.nanoTime() / 1000;
    }

    private static void row(String label, long totalUs, int n, String unit) {
        double per = n > 0 ? (double) totalUs / n : 0;
        System.out.printf("  %-30s %10d us   %12.0f %s/s%n",
                label, totalUs, per > 0 ? 1e6 / per : 0, unit);
    }

    public static void main(String[] args) {
        final int n = 10000;
        System.out.println("UTinyDB (Java) micro-benchmark — " + n + " docs");
        System.out.println("==================================================");

        Database db = Database.memory();
        Collection bench = db.collection("bench");

        // single insert 1k (auto-save off: memory db)
        {
            Collection small = db.collection("small");
            long t0 = nowUs();
            for (int i = 0; i < 1000; i++) {
                Doc d = new Doc();
                d.setInt("i", i);
                small.insert(d);
            }
            long t1 = nowUs();
            row("insert 1k (auto-save off)", t1 - t0, 1000, "docs");
        }

        // single insert 10k
        {
            long t0 = nowUs();
            for (int i = 0; i < n; i++) {
                Doc d = new Doc();
                d.setInt("i", i);
                d.setStr("name", "user" + i);
                bench.insert(d);
            }
            long t1 = nowUs();
            row("insert x N (auto-save off)", t1 - t0, n, "docs");
        }

        // insert_many (one save)
        {
            Collection batch = db.collection("batch");
            List<Doc> docs = new ArrayList<>(n);
            for (int i = 0; i < n; i++) {
                Doc d = new Doc();
                d.setInt("i", i);
                docs.add(d);
            }
            long t0 = nowUs();
            batch.insertMany(docs);
            long t1 = nowUs();
            row("insert_many N", t1 - t0, n, "docs");
        }

        // find x10 (match on field)
        {
            Doc q = new Doc();
            q.setInt("i", 1234);
            long t0 = nowUs();
            int found = 0;
            for (int r = 0; r < 10; r++) {
                found += bench.find(q).size();
            }
            long t1 = nowUs();
            row("find x10 (match on i)", t1 - t0, 10, "queries");
            System.out.println("  (found " + found + ")");
        }

        // save to a real file
        String path = "/tmp/utinydb_java_bench.json";
        try {
            Files.deleteIfExists(Paths.get(path));
        } catch (Exception ignored) {
        }
        {
            OpenOptions o = new OpenOptions().autoSave(false);
            Database fdb = Database.open(path, o);
            Collection col = fdb.collection("bench");
            List<Doc> docs = new ArrayList<>(n);
            for (int i = 0; i < n; i++) {
                Doc d = new Doc();
                d.setInt("i", i);
                d.setStr("name", "user" + i);
                docs.add(d);
            }
            col.insertMany(docs);   // auto-save off: no write yet
            long t0 = nowUs();
            boolean ok = fdb.save();
            long t1 = nowUs();
            row("save N (atomic)", t1 - t0, n, "docs");
            if (!ok) System.out.println("  (save FAILED)");
            fdb.close();
        }

        // reload
        {
            long t0 = nowUs();
            Database fdb = Database.open(path);
            long t1 = nowUs();
            int count = fdb != null ? fdb.collection("bench").count() : -1;
            row("reload N", t1 - t0, n, "docs");
            System.out.println("  (reloaded " + count + " docs)");
            if (fdb != null) fdb.close();
        }

        try {
            Files.deleteIfExists(Paths.get(path));
        } catch (Exception ignored) {
        }
        System.out.println("==================================================");
        System.out.println("done");
    }
}
