import utinydb.Doc;
import utinydb.ValType;

import java.util.Map;
import java.util.Optional;

/** Doc tests: types, defaults, strict getters, copy, field removal. */
public final class TestDoc {

    static void testDocTypes() {
        Doc d = new Doc();
        d.setStr("s", "hello");
        d.setInt("i", 42);
        d.setDbl("x", 3.5);
        d.setBool("b", true);
        d.setNull("n");

        UTest.check(d.getStr("s").equals("hello"), "getStr");
        UTest.eq(d.getInt("i"), 42, "getInt");
        UTest.eqD(d.getDbl("x"), 3.5, "getDbl");
        UTest.check(d.getBool("b"), "getBool");
        UTest.eqObj(d.getType("s"), ValType.STRING, "type string");
        UTest.eqObj(d.getType("i"), ValType.INT, "type int");
        UTest.eqObj(d.getType("x"), ValType.DOUBLE, "type double");
        UTest.eqObj(d.getType("b"), ValType.BOOL, "type bool");
        UTest.eqObj(d.getType("n"), ValType.NULL, "type null (present)");
        UTest.eqObj(d.getType("missing"), ValType.NULL, "type missing");
        UTest.eq(d.fieldCount(), 5, "field count");
    }

    static void testDocHas() {
        Doc d = new Doc();
        d.setStr("a", "x");
        d.setNull("z");
        UTest.check(d.has("a"), "has set field");
        UTest.check(d.has("z"), "has null-valued field");
        UTest.check(!d.has("b"), "has missing field");
    }

    static void testDocCopy() {
        Doc d = new Doc();
        d.setStr("name", "Alice");
        d.setInt("age", 30);
        Doc c = d.copy();
        UTest.check(c.getStr("name").equals("Alice"), "copy keeps fields");
        UTest.eq(c.getInt("age"), 30, "copy keeps ints");
        c.setStr("name", "Bob");
        UTest.check(d.getStr("name").equals("Alice"), "copy is independent");
    }

    static void testDocRemoveField() {
        Doc d = new Doc();
        d.setStr("a", "1");
        d.setStr("b", "2");
        d.removeField("a");
        UTest.check(!d.has("a"), "field removed");
        UTest.check(d.has("b"), "other field kept");

        // _id on a fresh doc (no real id yet) behaves like a normal field
        d.setInt("_id", 7);
        d.removeField("_id");
        UTest.check(!d.has("_id"), "fresh doc can drop _id field");
    }

    static void testDocOverwrite() {
        Doc d = new Doc();
        d.setStr("k", "v1");
        d.setStr("k", "v2");
        UTest.check(d.getStr("k").equals("v2"), "overwrite keeps one entry");
        UTest.eq(d.fieldCount(), 1, "no duplicate keys");
        d.setInt("k", 5);
        UTest.eq(d.getInt("k"), 5, "type change on overwrite");
    }

    static void testDocDefaults() {
        Doc d = new Doc();
        UTest.isNull(d.getStr("missing"), "getStr default null");
        UTest.eq(d.getInt("missing"), 0, "getInt default 0");
        UTest.eqD(d.getDbl("missing"), 0.0, "getDbl default 0");
        UTest.check(!d.getBool("missing"), "getBool default false");
        UTest.eq(d.getId(), -1, "default id -1");
        UTest.eq(d.fieldCount(), 0, "default empty");
        // coercion, like the C/C++ builds
        d.setDbl("pi", 3.14);
        UTest.eq(d.getInt("pi"), 3, "getInt coerces double (truncates)");
        d.setInt("n", 7);
        UTest.eqD(d.getDbl("n"), 7.0, "getDbl coerces int");
        d.setBool("t", true);
        UTest.eq(d.getInt("t"), 1, "getInt coerces bool");
        // strict getters do NOT coerce
        UTest.check(!d.tryGetInt("pi").isPresent(), "tryGetInt strict on double");
        UTest.check(!d.tryGetDbl("n").isPresent(), "tryGetDbl strict on int");
    }

    static void testDocTryGet() {
        Doc d = new Doc();
        d.setStr("s", "hello");
        d.setInt("i", 42);
        d.setDbl("x", 3.5);
        d.setBool("b", true);
        d.setNull("n");

        Optional<String> s = d.tryGetStr("s");
        UTest.check(s.isPresent() && s.get().equals("hello"), "tryGetStr hit");
        UTest.check(!d.tryGetStr("i").isPresent(), "tryGetStr wrong type");
        UTest.check(!d.tryGetStr("missing").isPresent(), "tryGetStr missing");
        UTest.check(d.tryGetInt("i").isPresent() && d.tryGetInt("i").getAsLong() == 42,
                "tryGetInt hit");
        UTest.check(!d.tryGetInt("s").isPresent(), "tryGetInt wrong type");
        UTest.check(!d.tryGetInt("missing").isPresent(), "tryGetInt missing");
        UTest.check(d.tryGetDbl("x").isPresent() && d.tryGetDbl("x").getAsDouble() == 3.5,
                "tryGetDbl hit");
        UTest.check(!d.tryGetDbl("i").isPresent(), "tryGetDbl wrong type");
        UTest.check(d.tryGetBool("b").isPresent() && d.tryGetBool("b").get(),
                "tryGetBool hit");
        UTest.check(!d.tryGetBool("i").isPresent(), "tryGetBool wrong type");
        // a null VALUE is present but not a string
        UTest.check(!d.tryGetStr("n").isPresent(), "tryGetStr on null value");
        UTest.check(d.has("n"), "but the field exists");
    }

    static void testDocFieldsView() {
        Doc d = new Doc();
        d.setStr("a", "1");
        d.setInt("b", 2);
        Map<String, Object> f = d.fields();
        UTest.eq(f.size(), 2, "view size");
        // insertion order preserved
        Object[] keys = f.keySet().toArray();
        UTest.eqObj(keys[0], "a", "first key order");
        UTest.eqObj(keys[1], "b", "second key order");
        boolean immutable = false;
        try {
            f.put("c", 3);
        } catch (UnsupportedOperationException e) {
            immutable = true;
        }
        UTest.check(immutable, "fields() view is unmodifiable");
    }
}
