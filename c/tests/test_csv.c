/*
 * test_csv.c — RFC 4180 CSV import/export (utdb-csv spec v1).
 * Shares the binary fixtures in tests/fixtures/ with the other builds.
 */

/* ---- export ---- */

static void test_csv_export_crlf_minimal(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *c = utinydb_collection(db, "t");

    UDoc *d = udoc_new();
    udoc_set_str(d, "plain", "abc");
    udoc_set_str(d, "comma", "x,y");
    udoc_set_str(d, "quote", "he said \"hi\"");
    udoc_set_str(d, "space", " spaced ");
    ucol_insert(c, d);
    udoc_free(d);

    char *text = ucol_to_csv(c, NULL);
    ASSERT_NOT_NULL(text, "to_csv returns text");
    ASSERT(strstr(text, "\r\n") != NULL, "CRLF endings");
    ASSERT(strstr(text, "_id,") == text, "_id is the first column");
    ASSERT(strstr(text, "\"x,y\"") != NULL, "comma field quoted");
    ASSERT(strstr(text, "\"he said \"\"hi\"\"\"") != NULL,
           "internal quotes doubled");
    ASSERT(strstr(text, ", spaced \r\n") != NULL,
           "spaces are data (never trimmed)");
    ASSERT(strstr(text, "\n") == strstr(text, "\r\n") + 1,
           "no bare LF outside CRLF");
    utdb__free(text);
    utinydb_close(db);
}

static void test_csv_export_bom_header_escape(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *c = utinydb_collection(db, "t");

    UDoc *d = udoc_new();
    udoc_set_str(d, "cmd", "=1+2");
    udoc_set_int(d, "n", 3);
    ucol_insert(c, d);
    udoc_free(d);

    UtCsvOptions o;
    utinydb_csv_options_default(&o);
    o.bom = 1;
    o.escape_formulas = 1;
    char *text = ucol_to_csv(c, &o);
    ASSERT_NOT_NULL(text, "bom export");
    ASSERT((unsigned char)text[0] == 0xef &&
           (unsigned char)text[1] == 0xbb &&
           (unsigned char)text[2] == 0xbf, "BOM = EF BB BF");
    ASSERT(strstr(text, "'=1+2") != NULL, "formula escaped with '");
    ASSERT(strstr(text, ",3\r\n") != NULL, "numbers untouched");
    utdb__free(text);

    o.bom = 0;
    o.header = 0;
    text = ucol_to_csv(c, &o);
    ASSERT(!((unsigned char)text[0] == 0xef &&
             (unsigned char)text[1] == 0xbb) &&
           strstr(text, "_id") == NULL,
           "header=0 writes no header row");
    utdb__free(text);
    utinydb_close(db);
}

/* ---- import ---- */

static void test_csv_import_inference(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *c = utinydb_collection(db, "t");
    int n = ucol_from_csv(c, "i,s,b,f,empty\n-3,007,true,2.5,\r\n", NULL);
    ASSERT_EQ(n, 1, "one row imported");
    UDoc *doc = ucol_get(c, 1);
    ASSERT_NOT_NULL(doc, "doc exists");
    long long iv = 0;
    double dv = 0;
    int bv = 0;
    ASSERT(udoc_try_get_int(doc, "i", &iv) && iv == -3, "int inference");
    ASSERT(udoc_get_type(doc, "s") == UTDB_STRING &&
           strcmp(udoc_get_str(doc, "s"), "007") == 0,
           "leading zero stays a string");
    ASSERT(udoc_try_get_bool(doc, "b", &bv) && bv == 1, "true -> bool");
    ASSERT(udoc_try_get_dbl(doc, "f", &dv) && dv == 2.5, "float inference");
    ASSERT(udoc_get_type(doc, "empty") == UTDB_NULL, "empty -> null");
    utinydb_close(db);
}

static void test_csv_import_quoted_always_string(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *c = utinydb_collection(db, "t");
    int n = ucol_from_csv(c, "a,b,c\n\"007\",\"\",\"30\"\r\n", NULL);
    ASSERT_EQ(n, 1, "one row");
    UDoc *doc = ucol_get(c, 1);
    ASSERT(udoc_get_type(doc, "a") == UTDB_STRING &&
           strcmp(udoc_get_str(doc, "a"), "007") == 0, "\"007\" is a string");
    ASSERT(udoc_get_type(doc, "b") == UTDB_STRING &&
           strcmp(udoc_get_str(doc, "b"), "") == 0, "\"\" is an empty string");
    ASSERT(udoc_get_type(doc, "c") == UTDB_STRING &&
           strcmp(udoc_get_str(doc, "c"), "30") == 0, "\"30\" is a string");
    utinydb_close(db);
}

static void test_csv_import_ragged_atomic(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *c = utinydb_collection(db, "t");
    ASSERT_EQ(ucol_from_csv(c, "a,b,c\n1\r\n", NULL), 1, "short row ok");
    UDoc *doc = ucol_get(c, 1);
    long long iv = 0;
    ASSERT(udoc_try_get_int(doc, "a", &iv) && iv == 1, "first cell kept");
    ASSERT(udoc_get_type(doc, "b") == UTDB_NULL, "missing cell = null");
    ASSERT(udoc_get_type(doc, "c") == UTDB_NULL, "missing cell = null 2");

    ASSERT_EQ(ucol_from_csv(c, "a,b\n1,2,3\n", NULL), -1,
              "too many cells -> -1");
    ASSERT_EQ((int)ucol_count(c), 1, "collection unchanged (atomic)");
    utinydb_close(db);
}

static void test_csv_import_errors(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *c = utinydb_collection(db, "t");
    ASSERT_EQ(ucol_from_csv(c, "a,a\n1,2\n", NULL), -1, "duplicate header");
    ASSERT_EQ(ucol_from_csv(c, "a,b\n", NULL), 0, "header only = 0 rows");
    UtCsvOptions o;
    utinydb_csv_options_default(&o);
    o.header = 0;
    ASSERT_EQ(ucol_from_csv(c, "1,2\n3,4\n", &o), -1, "header=0 refused");
    ASSERT_EQ(ucol_from_csv(c, "a,b\n\"unterminated", NULL), -1,
              "unterminated quote");
    ASSERT_EQ(ucol_from_csv(c, "", NULL), 0, "empty file = 0 rows");
    ASSERT_EQ((int)ucol_count(c), 0, "nothing was imported");
    utinydb_close(db);
}

static void test_csv_import_id_policy(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *c = utinydb_collection(db, "t");
    ASSERT_EQ(ucol_from_csv(c, "_id,x\n1,a\n7,b\n", NULL), 2, "two rows");
    ASSERT_NOT_NULL(ucol_get(c, 1), "id 1 preserved");
    ASSERT_NOT_NULL(ucol_get(c, 7), "id 7 preserved");
    ASSERT(strcmp(udoc_get_str(ucol_get(c, 7), "x"), "b") == 0,
           "payload of id 7");

    ASSERT_EQ(ucol_from_csv(c, "_id,x\n0,a\n1,b\n1,c\n", NULL), 3,
              "invalid + duplicate ids");
    ASSERT_NULL(ucol_get(c, 0), "id 0 never assigned");
    ASSERT_EQ((int)ucol_count(c), 5, "all five rows present");
    utinydb_close(db);
}

/* ---- shared fixtures ---- */

static void test_csv_fixture_no_final_crlf(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *c = utinydb_collection(db, "t");
    ASSERT_EQ(ucol_import_csv(c, "tests/fixtures/no_final_crlf.csv", NULL),
              2, "LF-only file imports");
    ASSERT_EQ((int)ucol_count(c), 2, "two rows");
    UDoc *a = ucol_get(c, 1);
    long long iv = 0;
    ASSERT(udoc_try_get_int(a, "a", &iv) && iv == 1, "row1 int");
    ASSERT(udoc_get_type(a, "b") == UTDB_STRING &&
           strcmp(udoc_get_str(a, "b"), "x") == 0, "quoted cell is a string");
    utinydb_close(db);
}

static void test_csv_fixture_ragged(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *c = utinydb_collection(db, "t");
    ASSERT_EQ(ucol_import_csv(c, "tests/fixtures/ragged_short.csv", NULL),
              2, "short rows pad with null");
    UDoc *r1 = ucol_get(c, 1);
    ASSERT(udoc_get_type(r1, "c") == UTDB_NULL, "row1 missing cell null");
    UDoc *r2 = ucol_get(c, 2);
    ASSERT(udoc_get_type(r2, "b") == UTDB_NULL, "row2 missing cell null");
    ASSERT_EQ(ucol_import_csv(c, "tests/fixtures/ragged_long.csv", NULL),
              -1, "too many cells -> -1");
    ASSERT_EQ((int)ucol_count(c), 2, "atomic: previous rows kept");
    utinydb_close(db);
}

static void test_csv_fixture_bom_semicolon(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *c = utinydb_collection(db, "t");
    UtCsvOptions o;
    utinydb_csv_options_default(&o);
    o.delimiter = ";";
    ASSERT_EQ(ucol_import_csv(c, "tests/fixtures/bom_semicolon.csv", &o),
              3, "BOM + semicolon file");
    UDoc *r1 = ucol_get(c, 1);
    ASSERT(strcmp(udoc_get_str(r1, "nom"), "Alice") == 0, "row1 name");
    long long iv = 0;
    ASSERT(udoc_try_get_int(r1, "age", &iv) && iv == 30, "row1 age int");
    UDoc *r2 = ucol_get(c, 2);
    double dv = 0;
    ASSERT(udoc_try_get_dbl(r2, "age", &dv) && dv == 25.5, "row2 age float");
    ASSERT(strcmp(udoc_get_str(r2, "ville"), "\xc2\xabParis\xc2\xbb") == 0,
           "UTF-8 guillemets preserved");
    UDoc *r3 = ucol_get(c, 3);
    ASSERT(strcmp(udoc_get_str(r3, "nom"), "Chlo\xc3\xa9") == 0,
           "UTF-8 name preserved");
    ASSERT(udoc_get_type(r3, "ville") == UTDB_NULL, "trailing empty = null");
    utinydb_close(db);
}

static void test_csv_fixture_injection_rfc4180(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *c = utinydb_collection(db, "t");
    ASSERT_EQ(ucol_import_csv(c, "tests/fixtures/injection.csv", NULL),
              4, "injection fixture");
    ASSERT(strcmp(udoc_get_str(ucol_get(c, 1), "name"), "=1+2") == 0,
           "formula kept verbatim on import");
    UDoc *r4 = ucol_get(c, 4);
    ASSERT(strcmp(udoc_get_str(r4, "name"),
                  "=HYPERLINK(\"http://evil\",\"x\")") == 0,
           "quoted field with quotes+commas decoded");
    ASSERT(udoc_get_type(r4, "score") == UTDB_STRING &&
           strcmp(udoc_get_str(r4, "score"), "=quoted-stays-string") == 0,
           "quoted formula stays a string");
    UtCsvOptions o;
    utinydb_csv_options_default(&o);
    o.escape_formulas = 1;
    char *text = ucol_to_csv(c, &o);
    ASSERT(strstr(text, "'=1+2") != NULL, "export escapes formulas");
    ASSERT(strstr(text, ",-5\r\n") != NULL, "numeric column stays clean");
    utdb__free(text);

    UCollection *c2 = utinydb_collection(db, "u");
    ASSERT_EQ(ucol_import_csv(c2, "tests/fixtures/rfc4180.csv", NULL),
              3, "RFC 4180 canonical sample");
    UDoc *row1 = ucol_get(c2, 1);
    long long iv = 0;
    double dv = 0;
    ASSERT(udoc_try_get_int(row1, "year", &iv) && iv == 1997, "year int");
    ASSERT(udoc_try_get_dbl(row1, "price", &dv) && dv == 3000.0,
           "price is a double");
    ASSERT(strcmp(udoc_get_str(row1, "description"),
                  "ac, abs, moonroof") == 0, "quoted comma field");
    UDoc *row2 = ucol_get(c2, 2);
    ASSERT(strcmp(udoc_get_str(row2, "model"),
                  "Venture \"Extended Edition\"") == 0, "doubled quotes");
    ASSERT(udoc_get_type(row2, "description") == UTDB_STRING &&
           strcmp(udoc_get_str(row2, "description"), "") == 0,
           "quoted empty stays a string");
    UDoc *row3 = ucol_get(c2, 3);
    ASSERT(udoc_try_get_int(row3, "price", &iv) && iv == 0,
           "0 is an int, not a float");
    utinydb_close(db);
}

static void test_csv_write_matches_reader(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *c = utinydb_collection(db, "t");
    UDoc *d = udoc_new();
    udoc_set_int(d, "n", 12);
    udoc_set_dbl(d, "f", -0.5);
    udoc_set_bool(d, "b", 0);
    udoc_set_str(d, "s", "hi,there");
    udoc_set_null(d, "empty");
    UDoc *stored = ucol_insert(c, d);
    udoc_free(d);
    ASSERT_NOT_NULL(stored, "inserted");

    const char *path = "/tmp/utinydb_csv_roundtrip.csv";
    ASSERT_EQ(ucol_export_csv(c, path, NULL), 1, "export to file");

    UTinyDB *db2 = utinydb_memory();
    UCollection *c2 = utinydb_collection(db2, "t");
    ASSERT_EQ(ucol_import_csv(c2, path, NULL), 1, "reimport");
    int id = stored->_id;
    UDoc *back = ucol_get(c2, id);
    ASSERT_NOT_NULL(back, "same id after roundtrip");
    long long iv = 0;
    double dv = 0;
    int bv = 1;
    ASSERT(udoc_try_get_int(back, "n", &iv) && iv == 12, "int roundtrip");
    ASSERT(udoc_try_get_dbl(back, "f", &dv) && dv == -0.5, "float roundtrip");
    ASSERT(udoc_try_get_bool(back, "b", &bv) && bv == 0, "bool roundtrip");
    ASSERT(strcmp(udoc_get_str(back, "s"), "hi,there") == 0,
           "comma string roundtrip");
    ASSERT(udoc_get_type(back, "empty") == UTDB_NULL, "null roundtrip");
    remove(path);
    utinydb_close(db2);
    utinydb_close(db);
}
