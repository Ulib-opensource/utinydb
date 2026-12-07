import utinydb.Collection;
import utinydb.CsvOptions;
import utinydb.Database;
import utinydb.Doc;
import utinydb.ValType;

import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.Paths;

/**
 * RFC 4180 CSV import/export (utdb-csv spec v1). Shares the binary
 * fixtures in ../../c/tests/fixtures/ with the other builds.
 */
public final class TestCsv {

    private TestCsv() {
    }

    private static String fx(String name) {
        return Paths.get("..", "c", "tests", "fixtures",
                         name).toString();
    }

    /* ------------------------------------------------------------ */
    /* Export                                                        */
    /* ------------------------------------------------------------ */

    public static void testCsvExportCrlfMinimal() {
        Database db = Database.memory();
        Collection c = db.collection("t");
        Doc d = new Doc();
        d.setStr("plain", "abc");
        d.setStr("comma", "x,y");
        d.setStr("quote", "he said \"hi\"");
        d.setStr("space", " spaced ");
        c.insert(d);

        String text = c.toCsv();
        UTest.check(text.contains("\r\n"), "CRLF endings");
        UTest.check(text.startsWith("_id,"), "_id first column");
        UTest.check(text.contains("\"x,y\""), "comma field quoted");
        UTest.check(text.contains("\"he said \"\"hi\"\"\""),
                    "internal quotes doubled");
        UTest.check(text.contains(", spaced \r\n"),
                    "spaces are data (never trimmed)");
        int firstLf = text.indexOf('\n');
        UTest.check(firstLf == text.indexOf("\r\n") + 1,
                    "no bare LF outside CRLF");
    }

    public static void testCsvExportBomHeaderEscape() throws Exception {
        Database db = Database.memory();
        Collection c = db.collection("t");
        Doc d = new Doc();
        d.setStr("cmd", "=1+2");
        d.setInt("n", 3);
        c.insert(d);

        CsvOptions o = new CsvOptions();
        o.bom = true;
        o.escapeFormulas = true;
        String text = c.toCsv(o);
        byte[] raw = text.getBytes(StandardCharsets.UTF_8);
        UTest.check(raw.length >= 3 && (raw[0] & 0xff) == 0xef &&
                    (raw[1] & 0xff) == 0xbb && (raw[2] & 0xff) == 0xbf,
                    "BOM = EF BB BF");
        UTest.check(text.contains("'=1+2"), "formula escaped");
        UTest.check(text.contains(",3\r\n"), "numbers untouched");

        o.bom = false;
        o.header = false;
        text = c.toCsv(o);
        UTest.check(!text.contains("_id"),
                    "header=0 writes no header row");
        UTest.check(text.contains("'=1+2"), "still escaped");

        Path tmp = Files.createTempFile("utinydb_csv", ".csv");
        try {
            UTest.check(c.exportCsv(tmp.toString(), o), "export to file");
            UTest.check(Files.exists(tmp), "file written");
        } finally {
            Files.deleteIfExists(tmp);
        }
    }

    /* ------------------------------------------------------------ */
    /* Import                                                        */
    /* ------------------------------------------------------------ */

    public static void testCsvImportInference() {
        Database db = Database.memory();
        Collection c = db.collection("t");
        UTest.eq(c.fromCsv("i,s,b,f,empty\n-3,007,true,2.5,\r\n"), 1,
                 "one row imported");
        Doc doc = c.get(1);
        UTest.check(doc != null, "doc exists");
        if (doc == null) return;
        UTest.eq(doc.tryGetInt("i").orElse(-999), -3, "int inference");
        UTest.check(doc.getType("s") == ValType.STRING &&
                    "007".equals(doc.getStr("s")),
                    "leading zero stays a string");
        UTest.check(doc.tryGetBool("b").orElse(false), "true -> bool");
        UTest.eqD(doc.tryGetDbl("f").orElse(0), 2.5, "float inference");
        UTest.check(doc.getType("empty") == ValType.NULL, "empty -> null");
    }

    public static void testCsvImportQuotedAlwaysString() {
        Database db = Database.memory();
        Collection c = db.collection("t");
        UTest.eq(c.fromCsv("a,b,c\n\"007\",\"\",\"30\"\r\n"), 1, "one row");
        Doc doc = c.get(1);
        UTest.check(doc != null, "doc exists");
        if (doc == null) return;
        UTest.check(doc.getType("a") == ValType.STRING &&
                    "007".equals(doc.getStr("a")), "\"007\" is a string");
        UTest.check(doc.getType("b") == ValType.STRING &&
                    "".equals(doc.getStr("b")), "\"\" is an empty string");
        UTest.check(doc.getType("c") == ValType.STRING &&
                    "30".equals(doc.getStr("c")), "\"30\" is a string");
    }

    public static void testCsvImportRaggedAtomic() {
        Database db = Database.memory();
        Collection c = db.collection("t");
        UTest.eq(c.fromCsv("a,b,c\n1\r\n"), 1, "short row ok");
        Doc doc = c.get(1);
        UTest.check(doc != null, "doc exists");
        if (doc == null) return;
        UTest.eq(doc.tryGetInt("a").orElse(-1), 1, "first cell kept");
        UTest.check(doc.getType("b") == ValType.NULL, "missing cell = null");
        UTest.check(doc.getType("c") == ValType.NULL, "missing cell null 2");

        UTest.eq(c.fromCsv("a,b\n1,2,3\n"), -1, "too many cells -> -1");
        UTest.eq(c.count(), 1, "collection unchanged (atomic)");
    }

    public static void testCsvImportErrors() {
        Database db = Database.memory();
        Collection c = db.collection("t");
        UTest.eq(c.fromCsv("a,a\n1,2\n"), -1, "duplicate header");
        UTest.eq(c.fromCsv("a,b\n"), 0, "header only = 0 rows");
        CsvOptions o = new CsvOptions();
        o.header = false;
        UTest.eq(c.fromCsv("1,2\n3,4\n", o), -1, "header=0 refused");
        UTest.eq(c.fromCsv("a,b\n\"unterminated"), -1, "unterminated quote");
        UTest.eq(c.fromCsv(""), 0, "empty file = 0 rows");
        UTest.eq(c.count(), 0, "nothing was imported");
    }

    public static void testCsvImportIdPolicy() {
        Database db = Database.memory();
        Collection c = db.collection("t");
        UTest.eq(c.fromCsv("_id,x\n1,a\n7,b\n"), 2, "two rows");
        UTest.check(c.get(1) != null, "id 1 preserved");
        UTest.check(c.get(7) != null, "id 7 preserved");
        UTest.check(c.get(7) != null && "b".equals(c.get(7).getStr("x")),
                    "payload of id 7");

        UTest.eq(c.fromCsv("_id,x\n0,a\n1,b\n1,c\n"), 3,
                 "invalid + duplicate ids");
        UTest.check(c.get(0) == null, "id 0 never assigned");
        UTest.eq(c.count(), 5, "all five rows present");
    }

    /* ------------------------------------------------------------ */
    /* Shared fixtures                                               */
    /* ------------------------------------------------------------ */

    public static void testCsvFixtureNoFinalCrlf() {
        Database db = Database.memory();
        Collection c = db.collection("t");
        UTest.eq(c.importCsv(fx("no_final_crlf.csv")), 2,
                 "LF-only file imports");
        Doc a = c.get(1);
        UTest.check(a != null, "row1 exists");
        if (a == null) return;
        UTest.eq(a.tryGetInt("a").orElse(-1), 1, "row1 int");
        UTest.check(a.getType("b") == ValType.STRING &&
                    "x".equals(a.getStr("b")),
                    "quoted cell is a string");
    }

    public static void testCsvFixtureRagged() {
        Database db = Database.memory();
        Collection c = db.collection("t");
        UTest.eq(c.importCsv(fx("ragged_short.csv")), 2,
                 "short rows pad with null");
        Doc r1 = c.get(1);
        Doc r2 = c.get(2);
        UTest.check(r1 != null && r1.getType("c") == ValType.NULL,
                    "row1 missing cell null");
        UTest.check(r2 != null && r2.getType("b") == ValType.NULL,
                    "row2 missing cell null");
        UTest.eq(c.importCsv(fx("ragged_long.csv")), -1,
                 "too many cells -> -1");
        UTest.eq(c.count(), 2, "atomic: previous rows kept");
    }

    public static void testCsvFixtureBomSemicolon() {
        Database db = Database.memory();
        Collection c = db.collection("t");
        CsvOptions o = new CsvOptions();
        o.delimiter = ";";
        UTest.eq(c.importCsv(fx("bom_semicolon.csv"), o), 3,
                 "BOM + semicolon file");
        Doc r1 = c.get(1);
        Doc r2 = c.get(2);
        Doc r3 = c.get(3);
        UTest.check(r1 != null && "Alice".equals(r1.getStr("nom")),
                    "row1 name");
        UTest.check(r1 != null && r1.tryGetInt("age").orElse(-1) == 30,
                    "row1 age int");
        UTest.check(r2 != null &&
                    r2.tryGetDbl("age").orElse(0) == 25.5,
                    "row2 age float");
        UTest.check(r2 != null && "«Paris»".equals(r2.getStr("ville")),
                    "UTF-8 guillemets preserved");
        UTest.check(r3 != null && "Chloé".equals(r3.getStr("nom")),
                    "UTF-8 name preserved");
        UTest.check(r3 != null && r3.getType("ville") == ValType.NULL,
                    "trailing empty = null");
    }

    public static void testCsvFixtureInjectionRfc4180() {
        Database db = Database.memory();
        Collection c = db.collection("t");
        UTest.eq(c.importCsv(fx("injection.csv")), 4, "injection fixture");
        Doc r1 = c.get(1);
        UTest.check(r1 != null && "=1+2".equals(r1.getStr("name")),
                    "formula kept verbatim on import");
        Doc r4 = c.get(4);
        UTest.check(r4 != null &&
                    "=HYPERLINK(\"http://evil\",\"x\")"
                            .equals(r4.getStr("name")),
                    "quoted field with quotes+commas decoded");
        UTest.check(r4 != null && r4.getType("score") == ValType.STRING &&
                    "=quoted-stays-string".equals(r4.getStr("score")),
                    "quoted formula stays a string");
        CsvOptions o = new CsvOptions();
        o.escapeFormulas = true;
        String text = c.toCsv(o);
        UTest.check(text.contains("'=1+2"), "export escapes formulas");
        UTest.check(text.contains(",-5\r\n"),
                    "numeric column stays clean");

        Collection u = db.collection("u");
        UTest.eq(u.importCsv(fx("rfc4180.csv")), 3,
                 "RFC 4180 canonical sample");
        Doc row1 = u.get(1);
        Doc row2 = u.get(2);
        Doc row3 = u.get(3);
        UTest.check(row1 != null &&
                    row1.tryGetInt("year").orElse(-1) == 1997, "year int");
        UTest.check(row1 != null &&
                    row1.tryGetDbl("price").orElse(0) == 3000.0,
                    "price is a double");
        UTest.check(row1 != null &&
                    "ac, abs, moonroof".equals(row1.getStr("description")),
                    "quoted comma field");
        UTest.check(row2 != null &&
                    "Venture \"Extended Edition\""
                            .equals(row2.getStr("model")),
                    "doubled quotes");
        UTest.check(row2 != null &&
                    row2.getType("description") == ValType.STRING &&
                    "".equals(row2.getStr("description")),
                    "quoted empty stays a string");
        UTest.check(row3 != null &&
                    row3.tryGetInt("price").orElse(-1) == 0,
                    "0 is an int, not a float");
    }

    public static void testCsvWriteMatchesReader() throws Exception {
        Database db = Database.memory();
        Collection c = db.collection("t");
        Doc d = new Doc();
        d.setInt("n", 12);
        d.setDbl("f", -0.5);
        d.setBool("b", false);
        d.setStr("s", "hi,there");
        d.setNull("empty");
        Doc stored = c.insert(d);

        Path tmp = Files.createTempFile("utinydb_csv", ".csv");
        try {
            UTest.check(c.exportCsv(tmp.toString()), "export to file");

            Database db2 = Database.memory();
            Collection c2 = db2.collection("t");
            UTest.eq(c2.importCsv(tmp.toString()), 1, "reimport");
            Doc back = c2.get(stored.getId());
            UTest.check(back != null, "same id after roundtrip");
            if (back == null) return;
            UTest.eq(back.tryGetInt("n").orElse(-1), 12, "int roundtrip");
            UTest.eqD(back.tryGetDbl("f").orElse(0), -0.5,
                      "float roundtrip");
            UTest.check(!back.tryGetBool("b").orElse(true),
                        "bool roundtrip");
            UTest.check("hi,there".equals(back.getStr("s")),
                        "comma string roundtrip");
            UTest.check(back.getType("empty") == ValType.NULL,
                        "null roundtrip");
        } finally {
            Files.deleteIfExists(tmp);
        }
    }
}
