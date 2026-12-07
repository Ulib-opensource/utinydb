import utinydb.Collection;
import utinydb.Database;
import utinydb.Doc;
import utinydb.FindOptions;

import java.nio.file.Files;
import java.nio.file.Paths;

/**
 * Demo — quick tour of the UTinyDB Java API.
 *
 * Run: {@code make demo} from java/.
 */
public final class Demo {

    public static void main(String[] args) {
        System.out.println("UTinyDB (Java) demo");
        System.out.println("===================");

        // fresh file
        try {
            Files.deleteIfExists(Paths.get("demo.json"));
        } catch (Exception ignored) {
        }

        try (Database db = Database.open("demo.json")) {
            Collection users = db.collection("users");

            Doc alice = new Doc();
            alice.setStr("name", "Alice");
            alice.setInt("age", 30);
            alice.setBool("active", true);
            users.insert(alice);

            Doc bob = new Doc();
            bob.setStr("name", "Bob");
            bob.setInt("age", 25);
            users.insert(bob);

            Doc charlie = new Doc();
            charlie.setStr("name", "Charlie");
            charlie.setInt("age", 35);
            users.insert(charlie);

            System.out.println("\nInserted " + users.count() + " users");

            // simple query
            Doc q = new Doc();
            q.setStr("name", "Alice");
            Doc found = users.findOne(q);
            System.out.println("Found: " + found.getStr("name") + " age=" + found.getInt("age"));

            // comparisons
            System.out.println("Over 25: " + users.findGt("age", 25).size());

            // sort + limit
            FindOptions opts = new FindOptions().sortBy("age").sortDesc(true).limit(2);
            System.out.print("Two oldest:");
            for (Doc d : users.find(new Doc(), opts)) {
                System.out.print(" " + d.getStr("name") + " (" + d.getInt("age") + ")");
            }
            System.out.println();

            // update by id
            Doc patch = new Doc();
            patch.setInt("age", 31);
            users.updateById(1, patch);
            System.out.println("Alice is now " + users.get(1).getInt("age"));

            // aggregations
            System.out.println("Avg age: " + users.avg("age"));
            System.out.println("Sum age: " + users.sumInt("age"));

            // batch: many writes, one save
            db.beginBatch();
            for (int i = 0; i < 100; i++) {
                Doc d = new Doc();
                d.setStr("name", "bulk" + i);
                users.insert(d);
            }
            db.endBatch();
            System.out.println("After bulk insert: " + users.count() + " users");

            // delete
            users.removeById(3);
            System.out.println("After deleting Charlie: " + users.count() + " users");

            System.out.println("\nFile saved to demo.json");
        }

        // reopen and show persistence
        try (Database db = Database.open("demo.json")) {
            System.out.println("Reopened: " + db.collection("users").count() + " users");
        }

        try {
            Files.deleteIfExists(Paths.get("demo.json"));
        } catch (Exception ignored) {
        }
    }
}
