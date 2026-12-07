/*
 * test_csv.cpp — RFC 4180 CSV import/export (utdb-csv spec v1).
 * Shares the binary fixtures in ../c/tests/fixtures/ with the other
 * builds (rfc4180, bom_semicolon, injection, ragged_*, no_final_crlf).
 */

namespace {

const char *csv_fx(const char *name)
{
    static std::string path;
    path = std::string("../c/tests/fixtures/") + name;
    return path.c_str();
}

} /* anonymous namespace */

/* ---- export ---- */

static void test_csv_export_crlf_minimal(void)
{
    auto db = Database::memory();
    auto& c = db->collection("t");

    Doc d;
    d.set_str("plain", "abc");
    d.set_str("comma", "x,y");
    d.set_str("quote", "he said \"hi\"");
    d.set_str("space", " spaced ");
    c.insert(d);

    std::string text = c.to_csv();
    ASSERT(text.find("\r\n") != std::string::npos, "CRLF endings");
    ASSERT(text.rfind("_id,", 0) == 0, "_id is the first column");
    ASSERT(text.find("\"x,y\"") != std::string::npos, "comma field quoted");
    ASSERT(text.find("\"he said \"\"hi\"\"\"") != std::string::npos,
           "internal quotes doubled");
    ASSERT(text.find(", spaced \r\n") != std::string::npos,
           "spaces are data (never trimmed)");
    ASSERT(text.find('\n') == text.find("\r\n") + 1,
           "no bare LF outside CRLF");
}

static void test_csv_export_bom_header_escape(void)
{
    auto db = Database::memory();
    auto& c = db->collection("t");

    Doc d;
    d.set_str("cmd", "=1+2");
    d.set_int("n", 3);
    c.insert(d);

    CsvOptions o;
    o.bom = true;
    o.escape_formulas = true;
    std::string text = c.to_csv(o);
    ASSERT(text.size() >= 3 &&
           static_cast<unsigned char>(text[0]) == 0xef &&
           static_cast<unsigned char>(text[1]) == 0xbb &&
           static_cast<unsigned char>(text[2]) == 0xbf, "BOM = EF BB BF");
    ASSERT(text.find("'=1+2") != std::string::npos, "formula escaped");
    ASSERT(text.find(",3\r\n") != std::string::npos, "numbers untouched");

    o.bom = false;
    o.header = false;
    text = c.to_csv(o);
    ASSERT(text.find("_id") == std::string::npos,
           "header=0 writes no header row");
    ASSERT(text.find("'=1+2") != std::string::npos, "still escaped");
}

/* ---- import ---- */

static void test_csv_import_inference(void)
{
    auto db = Database::memory();
    auto& c = db->collection("t");
    int n = c.from_csv("i,s,b,f,empty\n-3,007,true,2.5,\r\n");
    ASSERT_EQ(n, 1, "one row imported");
    const Doc *doc = c.get(1);
    ASSERT(doc != nullptr, "doc exists");
    if (!doc) return;
    ASSERT(doc->try_get_int("i").value_or(0) == -3, "int inference");
    ASSERT(doc->get_type("s") == ValType::String &&
           std::string(doc->get_str("s")) == "007",
           "leading zero stays a string");
    ASSERT(doc->try_get_bool("b").value_or(false) == true, "true -> bool");
    ASSERT(doc->try_get_dbl("f").value_or(0.0) == 2.5, "float inference");
    ASSERT(doc->get_type("empty") == ValType::Null, "empty -> null");
}

static void test_csv_import_quoted_always_string(void)
{
    auto db = Database::memory();
    auto& c = db->collection("t");
    int n = c.from_csv("a,b,c\n\"007\",\"\",\"30\"\r\n");
    ASSERT_EQ(n, 1, "one row");
    const Doc *doc = c.get(1);
    ASSERT(doc != nullptr, "doc exists");
    if (!doc) return;
    ASSERT(doc->get_type("a") == ValType::String &&
           std::string(doc->get_str("a")) == "007", "\"007\" is a string");
    ASSERT(doc->get_type("b") == ValType::String &&
           std::string(doc->get_str("b")) == "", "\"\" is an empty string");
    ASSERT(doc->get_type("c") == ValType::String &&
           std::string(doc->get_str("c")) == "30", "\"30\" is a string");
}

static void test_csv_import_ragged_atomic(void)
{
    auto db = Database::memory();
    auto& c = db->collection("t");
    ASSERT_EQ(c.from_csv("a,b,c\n1\r\n"), 1, "short row ok");
    const Doc *doc = c.get(1);
    ASSERT(doc != nullptr, "doc exists");
    if (!doc) return;
    ASSERT(doc->try_get_int("a").value_or(0) == 1, "first cell kept");
    ASSERT(doc->get_type("b") == ValType::Null, "missing cell = null");
    ASSERT(doc->get_type("c") == ValType::Null, "missing cell = null 2");

    ASSERT_EQ(c.from_csv("a,b\n1,2,3\n"), -1, "too many cells -> -1");
    ASSERT_EQ(c.count(), 1, "collection unchanged (atomic)");
}

static void test_csv_import_errors(void)
{
    auto db = Database::memory();
    auto& c = db->collection("t");
    ASSERT_EQ(c.from_csv("a,a\n1,2\n"), -1, "duplicate header");
    ASSERT_EQ(c.from_csv("a,b\n"), 0, "header only = 0 rows");
    CsvOptions o;
    o.header = false;
    ASSERT_EQ(c.from_csv("1,2\n3,4\n", o), -1, "header=0 refused");
    ASSERT_EQ(c.from_csv("a,b\n\"unterminated"), -1, "unterminated quote");
    ASSERT_EQ(c.from_csv(""), 0, "empty file = 0 rows");
    ASSERT_EQ(c.count(), 0, "nothing was imported");
}

static void test_csv_import_id_policy(void)
{
    auto db = Database::memory();
    auto& c = db->collection("t");
    ASSERT_EQ(c.from_csv("_id,x\n1,a\n7,b\n"), 2, "two rows");
    ASSERT(c.get(1) != nullptr, "id 1 preserved");
    ASSERT(c.get(7) != nullptr, "id 7 preserved");
    ASSERT(c.get(7) && std::string(c.get(7)->get_str("x")) == "b",
           "payload of id 7");

    ASSERT_EQ(c.from_csv("_id,x\n0,a\n1,b\n1,c\n"), 3,
              "invalid + duplicate ids");
    ASSERT(c.get(0) == nullptr, "id 0 never assigned");
    ASSERT_EQ(c.count(), 5, "all five rows present");
}

/* ---- shared fixtures ---- */

static void test_csv_fixture_no_final_crlf(void)
{
    auto db = Database::memory();
    auto& c = db->collection("t");
    ASSERT_EQ(c.import_csv(csv_fx("no_final_crlf.csv")), 2,
              "LF-only file imports");
    const Doc *a = c.get(1);
    ASSERT(a != nullptr, "row1 exists");
    if (!a) return;
    ASSERT(a->try_get_int("a").value_or(0) == 1, "row1 int");
    ASSERT(a->get_type("b") == ValType::String &&
           std::string(a->get_str("b")) == "x",
           "quoted cell is a string");
}

static void test_csv_fixture_ragged(void)
{
    auto db = Database::memory();
    auto& c = db->collection("t");
    ASSERT_EQ(c.import_csv(csv_fx("ragged_short.csv")), 2,
              "short rows pad with null");
    const Doc *r1 = c.get(1);
    const Doc *r2 = c.get(2);
    ASSERT(r1 && r1->get_type("c") == ValType::Null,
           "row1 missing cell null");
    ASSERT(r2 && r2->get_type("b") == ValType::Null,
           "row2 missing cell null");
    ASSERT_EQ(c.import_csv(csv_fx("ragged_long.csv")), -1,
              "too many cells -> -1");
    ASSERT_EQ(c.count(), 2, "atomic: previous rows kept");
}

static void test_csv_fixture_bom_semicolon(void)
{
    auto db = Database::memory();
    auto& c = db->collection("t");
    CsvOptions o;
    o.delimiter = ";";
    ASSERT_EQ(c.import_csv(csv_fx("bom_semicolon.csv"), o), 3,
              "BOM + semicolon file");
    const Doc *r1 = c.get(1);
    const Doc *r2 = c.get(2);
    const Doc *r3 = c.get(3);
    ASSERT(r1 && std::string(r1->get_str("nom")) == "Alice", "row1 name");
    ASSERT(r1 && r1->try_get_int("age").value_or(0) == 30, "row1 age int");
    ASSERT(r2 && r2->try_get_dbl("age").value_or(0.0) == 25.5,
           "row2 age float");
    ASSERT(r2 &&
           std::string(r2->get_str("ville")) ==
               "\xc2\xabParis\xc2\xbb",
           "UTF-8 guillemets preserved");
    ASSERT(r3 && std::string(r3->get_str("nom")) == "Chlo\xc3\xa9",
           "UTF-8 name preserved");
    ASSERT(r3 && r3->get_type("ville") == ValType::Null,
           "trailing empty = null");
}

static void test_csv_fixture_injection_rfc4180(void)
{
    auto db = Database::memory();
    auto& c = db->collection("t");
    ASSERT_EQ(c.import_csv(csv_fx("injection.csv")), 4, "injection fixture");
    const Doc *r1 = c.get(1);
    ASSERT(r1 && std::string(r1->get_str("name")) == "=1+2",
           "formula kept verbatim on import");
    const Doc *r4 = c.get(4);
    ASSERT(r4 &&
           std::string(r4->get_str("name")) ==
               "=HYPERLINK(\"http://evil\",\"x\")",
           "quoted field with quotes+commas decoded");
    ASSERT(r4 && r4->get_type("score") == ValType::String &&
           std::string(r4->get_str("score")) == "=quoted-stays-string",
           "quoted formula stays a string");
    CsvOptions o;
    o.escape_formulas = true;
    std::string text = c.to_csv(o);
    ASSERT(text.find("'=1+2") != std::string::npos, "export escapes");
    ASSERT(text.find(",-5\r\n") != std::string::npos,
           "numeric column stays clean");

    auto& u = db->collection("u");
    ASSERT_EQ(u.import_csv(csv_fx("rfc4180.csv")), 3,
              "RFC 4180 canonical sample");
    const Doc *row1 = u.get(1);
    const Doc *row2 = u.get(2);
    const Doc *row3 = u.get(3);
    ASSERT(row1 && row1->try_get_int("year").value_or(0) == 1997,
           "year int");
    ASSERT(row1 && row1->try_get_dbl("price").value_or(0.0) == 3000.0,
           "price is a double");
    ASSERT(row1 &&
           std::string(row1->get_str("description")) == "ac, abs, moonroof",
           "quoted comma field");
    ASSERT(row2 &&
           std::string(row2->get_str("model")) ==
               "Venture \"Extended Edition\"",
           "doubled quotes");
    ASSERT(row2 && row2->get_type("description") == ValType::String &&
           std::string(row2->get_str("description")) == "",
           "quoted empty stays a string");
    ASSERT(row3 && row3->try_get_int("price").value_or(-1) == 0,
           "0 is an int, not a float");
}

static void test_csv_write_matches_reader(void)
{
    auto db = Database::memory();
    auto& c = db->collection("t");
    Doc d;
    d.set_int("n", 12);
    d.set_dbl("f", -0.5);
    d.set_bool("b", false);
    d.set_str("s", "hi,there");
    d.set_null("empty");
    Doc& stored = c.insert(d);

    const char *path = "/tmp/utinydb_cpp_csv_roundtrip.csv";
    ASSERT(c.export_csv(path), "export to file");

    auto db2 = Database::memory();
    auto& c2 = db2->collection("t");
    ASSERT_EQ(c2.import_csv(path), 1, "reimport");
    const Doc *back = c2.get(stored.id());
    ASSERT(back != nullptr, "same id after roundtrip");
    if (!back) return;
    ASSERT(back->try_get_int("n").value_or(0) == 12, "int roundtrip");
    ASSERT(back->try_get_dbl("f").value_or(0.0) == -0.5, "float roundtrip");
    ASSERT(back->try_get_bool("b").value_or(true) == false,
           "bool roundtrip");
    ASSERT(std::string(back->get_str("s")) == "hi,there",
           "comma string roundtrip");
    ASSERT(back->get_type("empty") == ValType::Null, "null roundtrip");
    std::remove(path);
}
