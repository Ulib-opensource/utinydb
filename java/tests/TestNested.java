import utinydb.Collection;
import utinydb.Database;
import utinydb.Doc;
import utinydb.Json;
import utinydb.ValType;

import java.util.List;
import java.util.Map;

/**
 * Nested values (objects &amp; arrays) — storage, JSON round-trip,
 * dot-path queries, copy semantics, CSV cell rendering.
 */
public final class TestNested {
    private TestNested() {
    }

    public static void testNestedParse() {
        Database db = Database.memory();
        String json = "{\"c\":[{\"name\":\"Ada\"," +
                "\"address\":{\"city\":\"Nice\",\"zip\":6000}," +
                "\"tags\":[\"a\",\"b\"]}]}";
        UTest.check(Json.parse(db, json), "parse nested");
        Doc doc = db.collection("c").docAt(0);
        UTest.check(doc.getType("address") == ValType.OBJECT,
                "object type");
        UTest.check(doc.getType("tags") == ValType.ARRAY, "array type");
        Object addr = doc.fields().get("address");
        UTest.check(addr instanceof Map<?, ?> m
                && "Nice".equals(m.get("city")), "nested read");
        UTest.check(((Map<?, ?>) addr).get("zip").equals(6000L),
                "nested int preserved");
        UTest.eqObj(doc.fields().get("tags"), List.of("a", "b"),
                "list preserved");
    }

    public static void testNestedRoundtrip() {
        Database db = Database.memory();
        String json = "{\"c\":[{\"_id\":1," +
                "\"deep\":{\"a\":{\"b\":[1,2,{\"c\":true}]}," +
                "\"xs\":[[1],2]}}]}";
        UTest.check(Json.parse(db, json), "parse deep");
        Doc doc = db.collection("c").docAt(0);

        String compact = Json.write(db, false);
        Database db2 = Database.memory();
        UTest.check(Json.parse(db2, compact), "reparse compact");
        UTest.eqObj(db2.collection("c").docAt(0).fields(), doc.fields(),
                "compact round-trip");

        String pretty = Json.write(db, true);
        Database db3 = Database.memory();
        UTest.check(Json.parse(db3, pretty), "reparse pretty");
        UTest.eqObj(db3.collection("c").docAt(0).fields(), doc.fields(),
                "pretty round-trip");
    }

    public static void testNestedQuery() {
        Database db = Database.memory();
        Collection c = db.collection("t");
        Doc d = new Doc();
        d.setStr("name", "Ada");
        d.setValue("address", new java.util.LinkedHashMap<>(Map.of(
                "city", "Nice", "zip", 6000L)));
        d.setValue("tags", List.of("x", "y"));
        c.insert(d);

        Doc q = new Doc();
        q.setValue("address.city", "Nice");
        UTest.eq(c.find(q).size(), 1, "dot-path matches");

        Doc q2 = new Doc();
        q2.setValue("address.city", "Paris");
        UTest.eq(c.find(q2).size(), 0, "dot-path mismatch");

        Doc q3 = new Doc();
        q3.setValue("address.zip", 6000L);
        UTest.eq(c.find(q3).size(), 1, "nested int match");

        /* python _resolve: list indices are NOT reachable from queries */
        Doc q4 = new Doc();
        q4.setValue("tags.0", "x");
        UTest.eq(c.find(q4).size(), 0, "list index not resolved");

        Doc q5 = new Doc();
        q5.setValue("tags", List.of("x", "y"));
        UTest.eq(c.find(q5).size(), 1, "whole-list equality");
    }

    public static void testNestedCopy() {
        Database db = Database.memory();
        Collection c = db.collection("t");
        Doc d = new Doc();
        d.setValue("obj", new java.util.LinkedHashMap<>(Map.of("n", 1L)));
        c.insert(d);

        List<Doc> list = c.toList();
        list.get(0).setValue("obj",
                new java.util.LinkedHashMap<>(Map.of("n", 99L)));
        Object orig = c.docAt(0).fields().get("obj");
        UTest.eqObj(((Map<?, ?>) orig).get("n"), 1L,
                "insert stored its own copy");

        Doc doc = new Doc();
        doc.setValue("obj",
                new java.util.LinkedHashMap<>(Map.of("n", 5L)));
        Doc copy = doc.copy();
        copy.setValue("obj",
                new java.util.LinkedHashMap<>(Map.of("n", 7L)));
        UTest.eqObj(((Map<?, ?>) doc.fields().get("obj")).get("n"), 5L,
                "Doc.copy deep");
    }

    public static void testNestedCsv() {
        Database db = Database.memory();
        Collection c = db.collection("t");
        Doc d = new Doc();
        d.setStr("name", "Ada");
        d.setValue("address",
                new java.util.LinkedHashMap<>(Map.of("city", "Nice")));
        c.insert(d);

        String text = c.toCsv();
        UTest.check(text.contains("\"{\"\"city\"\":\"\"Nice\"\"}\""),
                "CSV cell is JSON (RFC-quoted)");

        Doc d2 = new Doc();
        d2.setStr("name", "Bob");
        d2.setValue("obj",
                new java.util.LinkedHashMap<>(Map.of("s", "a,b")));
        c.insert(d2);
        String text2 = c.toCsv();
        UTest.check(text2.contains("\"{\"\"s\"\":\"\"a,b\"\"}\""),
                "nested CSV quoted");
    }
}
