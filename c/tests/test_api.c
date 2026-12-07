/*
 * test_api.c — new API surface: return codes, accessors, getters,
 * ownership helpers, aggregation _out, versioning, validate_file.
 */

#include <unistd.h>

static void test_version_and_strerror(void)
{
    ASSERT(strcmp(utinydb_version(), "1.0.0") == 0, "version string");
    ASSERT_EQ(UTINYDB_VERSION_MAJOR, 1, "major");
    ASSERT_EQ(UTINYDB_FORMAT_VERSION, 1, "format version");
    ASSERT(strcmp(utinydb_strerror(UTINYDB_OK), "success") == 0, "str ok");
    ASSERT(strstr(utinydb_strerror(UTINYDB_ERR_READONLY), "read-only") != NULL,
           "readonly text");
    ASSERT(utinydb_strerror(999) != NULL, "unknown code has text");
}

static void test_setters_return_codes(void)
{
    UDoc *d = udoc_new();
    ASSERT_EQ(udoc_set_str(d, "k", "v"), 1, "set_str ok");
    ASSERT_EQ(udoc_set_int(d, NULL, 1), 0, "NULL key fails");
    ASSERT_EQ(udoc_set_int(NULL, "k", 1), 0, "NULL doc fails");
    ASSERT_EQ(udoc_set_dbl(d, "d", 1.5), 1, "set_dbl ok");
    ASSERT_EQ(udoc_set_bool(d, "b", 1), 1, "set_bool ok");
    ASSERT_EQ(udoc_set_null(d, "n"), 1, "set_null ok");
    /* set_str(NULL value) stores a JSON null */
    ASSERT_EQ(udoc_set_str(d, "e", NULL), 1, "set_str NULL val ok");
    ASSERT_EQ(udoc_get_type(d, "e"), UTDB_NULL, "NULL val -> null type");
    udoc_free(d);
}

static void test_strn_and_str_len(void)
{
    UDoc *d = udoc_new();
    ASSERT_EQ(udoc_set_strn(d, "s", "hello world", 5), 1, "set_strn");
    ASSERT(strcmp(udoc_get_str(d, "s"), "hello") == 0, "strn prefix");
    ASSERT_EQ(udoc_get_str_len(d, "s"), 5, "str_len");
    ASSERT_EQ(udoc_get_str_len(d, "nope"), -1, "str_len missing");
    ASSERT_EQ(udoc_get_str_len(NULL, "s"), -1, "str_len NULL doc");
    udoc_free(d);
}

static void test_try_getters(void)
{
    UDoc *d = udoc_new();
    udoc_set_int(d, "i", 42);
    udoc_set_dbl(d, "f", 2.5);
    udoc_set_bool(d, "b", 1);
    udoc_set_str(d, "s", "x");
    udoc_set_null(d, "n");

    long long iv = 0;
    ASSERT_EQ(udoc_try_get_int(d, "i", &iv), 1, "try int");
    ASSERT_EQ((int)iv, 42, "try int value");
    ASSERT_EQ(udoc_try_get_int(d, "f", &iv), 0, "try int on double fails");
    ASSERT_EQ(udoc_try_get_int(d, "n", &iv), 0, "try int on null fails");
    ASSERT_EQ(udoc_try_get_int(d, "missing", &iv), 0, "try int missing");
    ASSERT_EQ(udoc_try_get_int(d, "i", NULL), 0, "try int NULL out");

    double dv = 0;
    ASSERT_EQ(udoc_try_get_dbl(d, "f", &dv), 1, "try dbl");
    ASSERT(dv == 2.5, "try dbl value");
    ASSERT_EQ(udoc_try_get_dbl(d, "i", &dv), 0, "try dbl on int fails");

    int bv = 0;
    ASSERT_EQ(udoc_try_get_bool(d, "b", &bv), 1, "try bool");
    ASSERT_EQ(bv, 1, "try bool value");
    ASSERT_EQ(udoc_try_get_bool(d, "i", &bv), 0, "try bool on int fails");

    const char *sv = NULL;
    ASSERT_EQ(udoc_try_get_str(d, "s", &sv), 1, "try str");
    ASSERT(strcmp(sv, "x") == 0, "try str value");
    ASSERT_EQ(udoc_try_get_str(d, "i", &sv), 0, "try str on int fails");
    udoc_free(d);
}

static void test_getters_with_default(void)
{
    UDoc *d = udoc_new();
    udoc_set_int(d, "age", 25);
    udoc_set_dbl(d, "score", 4.5);
    udoc_set_str(d, "name", "A");
    udoc_set_bool(d, "ok", 1);

    ASSERT_EQ((int)udoc_get_int_or(d, "missing", -1), -1, "int_or missing");
    ASSERT_EQ((int)udoc_get_int_or(d, "age", -1), 25, "int_or value");
    ASSERT_EQ((int)udoc_get_int_or(d, "name", -1), -1, "int_or wrong type");
    ASSERT_EQ((int)udoc_get_int_or(d, "score", -1), 4, "int_or truncates dbl");
    ASSERT(udoc_get_dbl_or(d, "age", -1.0) == 25.0, "dbl_or promotes int");
    ASSERT(udoc_get_dbl_or(d, "missing", -1.0) == -1.0, "dbl_or missing");
    ASSERT(udoc_get_dbl_or(d, "name", -1.0) == -1.0, "dbl_or wrong type");
    ASSERT(strcmp(udoc_get_str_or(d, "name", "Z"), "A") == 0, "str_or value");
    ASSERT(strcmp(udoc_get_str_or(d, "missing", "Z"), "Z") == 0, "str_or missing");
    ASSERT(strcmp(udoc_get_str_or(d, "age", "Z"), "Z") == 0, "str_or wrong type");
    ASSERT_EQ(udoc_get_bool_or(d, "ok", -1), 1, "bool_or value");
    ASSERT_EQ(udoc_get_bool_or(d, "missing", -1), -1, "bool_or missing");
    udoc_free(d);
}

static void test_contains_rename_clear_reserve(void)
{
    UDoc *d = udoc_new();
    udoc_set_str(d, "a", "1");
    udoc_set_str(d, "b", "2");

    ASSERT_EQ(udoc_contains_key(d, "a"), 1, "contains");
    ASSERT_EQ(udoc_contains_key(d, "z"), 0, "contains missing");

    ASSERT_EQ(udoc_rename_field(d, "a", "a2"), 1, "rename ok");
    ASSERT_EQ(udoc_has(d, "a"), 0, "old gone");
    ASSERT(strcmp(udoc_get_str(d, "a2"), "1") == 0, "new value kept");
    ASSERT_EQ(udoc_rename_field(d, "a2", "b"), 0, "refuse overwrite");
    ASSERT_EQ(udoc_rename_field(d, "zz", "q"), 0, "missing source");
    ASSERT_EQ(udoc_rename_field(NULL, "a", "b"), 0, "NULL doc");

    ASSERT_EQ(udoc_remove_field(d, "a2"), 1, "remove ok");
    ASSERT_EQ(udoc_remove_field(d, "a2"), 0, "remove absent");
    ASSERT_EQ(udoc_remove_field(NULL, "a"), 0, "remove NULL");

    ASSERT_EQ((int)udoc_reserve(d, 100), 1, "reserve");
    ASSERT(udoc_field_count(d) >= 1, "reserve keeps fields");

    udoc_clear(d);
    ASSERT_EQ((int)udoc_field_count(d), 0, "cleared");
    udoc_free(d);
    udoc_clear(NULL);   /* must tolerate NULL */
}

static void test_field_iteration(void)
{
    UDoc *d = udoc_new();
    udoc_set_int(d, "x", 1);
    udoc_set_str(d, "y", "2");

    size_t n = 0;
    int saw_x = 0, saw_y = 0;
    udoc_foreach(d, k, v) {
        n++;
        if (strcmp(k, "x") == 0 && v->type == UTDB_INT && v->int_val == 1)
            saw_x = 1;
        if (strcmp(k, "y") == 0 && v->type == UTDB_STRING && v->str_val &&
            strcmp(v->str_val, "2") == 0)
            saw_y = 1;
    }
    ASSERT_EQ((int)n, 2, "two fields");
    ASSERT(saw_x && saw_y, "both fields seen");
    ASSERT(udoc_field_at(d, 99) == NULL, "field_at OOB");
    ASSERT(udoc_field_at(NULL, 0) == NULL, "field_at NULL");
    udoc_free(d);
}

static void test_equals_and_matches(void)
{
    UDoc *a = udoc_new();
    UDoc *b = udoc_new();
    udoc_set_int(a, "i", 1);
    udoc_set_str(a, "s", "x");
    /* same fields, different insertion order -> equal */
    udoc_set_str(b, "s", "x");
    udoc_set_int(b, "i", 1);
    ASSERT_EQ(udoc_equals(a, b), 1, "order-insensitive equality");
    udoc_set_int(b, "i", 2);
    ASSERT_EQ(udoc_equals(a, b), 0, "value differs");
    ASSERT_EQ(udoc_equals(a, NULL), 0, "one NULL");
    ASSERT_EQ(udoc_equals(NULL, NULL), 1, "both NULL");

    UDoc *q = udoc_new();
    ASSERT_EQ(udoc_matches(a, q), 1, "empty query matches");
    ASSERT_EQ(udoc_matches(a, NULL), 1, "NULL query matches");
    udoc_set_int(q, "i", 1);
    ASSERT_EQ(udoc_matches(a, q), 1, "match");
    udoc_set_int(q, "i", 9);
    ASSERT_EQ(udoc_matches(a, q), 0, "no match");
    ASSERT_EQ(udoc_matches(NULL, q), 0, "NULL doc");
    udoc_free(q);
    udoc_free(a);
    udoc_free(b);
}

static void test_collection_accessors(void)
{
    UTinyDB *db = utinydb_memory();
    ASSERT_NOT_NULL(db, "memory db");

    UCollection *users = utinydb_collection(db, "users");
    ASSERT_NOT_NULL(users, "create users");
    ASSERT(strcmp(ucol_name(users), "users") == 0, "ucol_name");
    ASSERT(ucol_database(users) == db, "ucol_database");

    /* same pointer on second call */
    ASSERT(utinydb_collection(db, "users") == users, "stable pointer");

    /* reserved / invalid names */
    ASSERT(utinydb_collection(db, "_meta") == NULL, "_meta reserved");
    ASSERT_EQ(utinydb_last_error(db), UTINYDB_ERR_INVALID, "err invalid");
    ASSERT(utinydb_collection(db, "") == NULL, "empty name");
    ASSERT(utinydb_collection(db, "9x") == NULL, "digit first");
    ASSERT(utinydb_collection(db, "has space") == NULL, "space");
    ASSERT(utinydb_collection(db, "way.too.long.name.that.exceeds.limits.for.sure.here") == NULL,
           "too long");
    ASSERT_EQ((int)utinydb_collection_count(db), 1, "one collection");

    ASSERT_EQ(utinydb_has_collection(db, "users"), 1, "has");
    ASSERT_EQ(utinydb_has_collection(db, "ghost"), 0, "no ghost");
    ASSERT(utinydb_get_collection(db, "ghost") == NULL, "get no create");
    ASSERT_EQ(utinydb_has_collection(db, "ghost"), 0, "still not created");
    ASSERT(utinydb_get_collection(db, NULL) == NULL, "get NULL");

    utinydb_collection(db, "teams");
    const char *names[8];
    ASSERT_EQ(utinydb_collection_names(db, names, 8), 2, "names count");
    ASSERT_EQ(utinydb_collection_names(NULL, names, 8), 0, "names NULL db");
    ASSERT_EQ(utinydb_collection_names(db, NULL, 8), 0, "names NULL out");
    ASSERT_EQ(utinydb_collection_names(db, names, 0), 0, "names max 0");

    /* drop semantics */
    ASSERT_EQ(utinydb_drop(db, "ghost"), 0, "drop missing");
    ASSERT_EQ(utinydb_drop(db, "teams"), 1, "drop existing");
    ASSERT_EQ(utinydb_drop(db, "teams"), 0, "drop again");
    ASSERT_EQ((int)utinydb_collection_count(db), 1, "one left");
    ASSERT_EQ(utinydb_drop(NULL, "users"), 0, "drop NULL db");
    ASSERT_EQ(utinydb_drop(db, NULL), 0, "drop NULL name");

    utinydb_close(db);
}

static void test_collection_positional(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *col = utinydb_collection(db, "t");
    ASSERT(ucol_first(col) == NULL, "empty first");
    ASSERT(ucol_last(col) == NULL, "empty last");

    UDoc *d = udoc_new();
    udoc_set_str(d, "k", "v");
    UDoc *i1 = ucol_insert(col, d);
    udoc_set_str(d, "k", "w");
    UDoc *i2 = ucol_insert(col, d);
    udoc_free(d);

    ASSERT(ucol_first(col) == i1, "first");
    ASSERT(ucol_last(col) == i2, "last");
    ASSERT_EQ(ucol_next_id(col), 3, "next_id");
    ASSERT_EQ(ucol_exists_id(col, 1), 1, "exists 1");
    ASSERT_EQ(ucol_exists_id(col, 3), 0, "no id 3");
    ASSERT_EQ((int)ucol_count(col), 2, "count");
    ASSERT_EQ(ucol_is_empty(col), 0, "not empty");
    ASSERT_EQ(ucol_clear(col), 1, "clear");
    ASSERT_EQ(ucol_clear(col), 0, "clear empty");
    ASSERT_EQ(ucol_is_empty(col), 1, "empty now");
    utinydb_close(db);
}

static void test_update_delete_error_codes(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *col = utinydb_collection(db, "t");
    UDoc *d = udoc_new();
    udoc_set_str(d, "k", "v");
    ucol_insert(col, d);
    udoc_free(d);

    UDoc *up = udoc_new();
    udoc_set_str(up, "k", "w");
    ASSERT_EQ(ucol_update_by_id(col, 1, NULL), -1, "update NULL data");
    ASSERT_EQ(ucol_update_by_id(col, 99, up), 0, "update absent id");
    ASSERT_EQ(ucol_update_by_id(col, 1, up), 1, "update existing");
    udoc_free(up);
    ASSERT_EQ(ucol_delete_by_id(col, 99), 0, "delete absent id");
    ASSERT_EQ(ucol_delete_by_id(col, 1), 1, "delete existing");
    ASSERT_EQ(ucol_delete_by_id(col, 1), 0, "delete gone");
    ASSERT_EQ(ucol_delete_by_id(NULL, 1), -1, "delete NULL col");
    /* last_error is sticky: it records the last FAILURE until cleared */
    ASSERT_EQ(utinydb_last_error(db), UTINYDB_ERR_NULL, "failure recorded");
    utinydb_clear_error(db);
    ASSERT_EQ(utinydb_last_error(db), UTINYDB_OK, "cleared");
    ASSERT_EQ(utinydb_last_error(NULL), UTINYDB_ERR_NULL, "NULL db error");
    utinydb_close(db);
}

static void test_insert_many_prealloc_and_partial(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *col = utinydb_collection(db, "t");
    UDoc *a = udoc_new(); udoc_set_str(a, "k", "a");
    UDoc *b = udoc_new(); udoc_set_str(b, "k", "b");
    const UDoc *docs[3];
    docs[0] = a;
    docs[1] = NULL;      /* partial: NULL entries are skipped */
    docs[2] = b;
    ASSERT_EQ(ucol_insert_many(col, docs, 3), 2, "inserted 2 of 3");
    ASSERT_EQ((int)ucol_count(col), 2, "count");
    udoc_free(a);
    udoc_free(b);
    ASSERT_EQ(ucol_insert_many(col, NULL, 3), 0, "NULL docs");
    ASSERT_EQ(ucol_insert_many(NULL, docs, 1), 0, "NULL col");
    utinydb_close(db);
}

static void test_aggregation_out_variants(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *col = utinydb_collection(db, "t");

    long long ll = -777;
    double dd = -777.0;
    ASSERT_EQ(ucol_min_int_out(col, "n", &ll), 0, "empty min");
    ASSERT_EQ((int)ll, 0, "empty min out zeroed");
    ASSERT_EQ(ucol_max_int_out(col, "n", &ll), 0, "empty max");
    ASSERT_EQ(ucol_sum_int_out(col, "n", &ll), 0, "empty sum");
    ASSERT_EQ(ucol_avg_out(col, "n", &dd), 0, "empty avg");
    ASSERT_EQ(ucol_min_int_out(col, "n", NULL), 0, "NULL out");

    UDoc *d1 = udoc_new(); udoc_set_int(d1, "n", 10);
    UDoc *d2 = udoc_new(); udoc_set_dbl(d2, "n", 20.5);
    UDoc *d3 = udoc_new(); udoc_set_str(d3, "n", "not a number");
    UDoc *d4 = udoc_new(); udoc_set_str(d4, "other", "x");
    ucol_insert(col, d1); ucol_insert(col, d2);
    ucol_insert(col, d3); ucol_insert(col, d4);
    udoc_free(d1); udoc_free(d2); udoc_free(d3); udoc_free(d4);

    /* mixed int/double, non-numeric and missing skipped */
    ASSERT_EQ(ucol_min_int_out(col, "n", &ll), 1, "min found");
    ASSERT_EQ((int)ll, 10, "min value");
    ASSERT_EQ(ucol_max_int_out(col, "n", &ll), 1, "max found");
    ASSERT_EQ((int)ll, 20, "max truncates 20.5");
    ASSERT_EQ(ucol_sum_int_out(col, "n", &ll), 1, "sum found");
    ASSERT_EQ((int)ll, 30, "sum 10+20");
    ASSERT_EQ(ucol_avg_out(col, "n", &dd), 1, "avg found");
    ASSERT(dd > 15.2 && dd < 15.4, "avg 15.25");
    ASSERT_EQ(ucol_count_field(col, "n"), 3, "count_field");
    ASSERT_EQ((int)ucol_count_field(col, "zzz"), 0, "count_field missing");
    ASSERT_EQ((int)ucol_count_field(NULL, "n"), 0, "count_field NULL");

    /* legacy wrappers still work */
    ASSERT_EQ((int)ucol_min_int(col, "n"), 10, "legacy min");
    ASSERT_EQ((int)ucol_max_int(col, "n"), 20, "legacy max");
    ASSERT_EQ((int)ucol_sum_int(col, "n"), 30, "legacy sum");
    ASSERT(ucol_avg(col, "n") > 15.2, "legacy avg");
    ASSERT_EQ((int)ucol_min_int(col, "zzz"), 0, "legacy no data -> 0");

    utinydb_close(db);
}

static void test_validate_file(void)
{
    const char *ok = "/tmp/utinydb_v_ok.json";
    const char *bad = "/tmp/utinydb_v_bad.json";
    const char *empty = "/tmp/utinydb_v_empty.json";
    const char *newer = "/tmp/utinydb_v_newer.json";
    const char *dup = "/tmp/utinydb_v_dup.json";

    remove(ok); remove(bad); remove(empty); remove(newer); remove(dup);

    ASSERT_EQ(utinydb_validate_file(NULL), UTINYDB_ERR_NULL, "NULL path");
    ASSERT_EQ(utinydb_validate_file("/tmp/utinydb_never_exists.json"),
              UTINYDB_OK, "missing file is valid");

    FILE *f = fopen(empty, "w"); fclose(f);
    ASSERT_EQ(utinydb_validate_file(empty), UTINYDB_OK, "empty file");

    f = fopen(bad, "w"); fputs("{ not json", f); fclose(f);
    ASSERT_EQ(utinydb_validate_file(bad), UTINYDB_ERR_JSON, "bad json");

    f = fopen(newer, "w");
    fputs("{\"_meta\": {\"version\": 99}, \"t\": []}", f);
    fclose(f);
    ASSERT_EQ(utinydb_validate_file(newer), UTINYDB_ERR_VERSION, "newer version");

    f = fopen(dup, "w");
    fputs("{\"t\": [{\"_id\": 1}, {\"_id\": 1}]}", f);
    fclose(f);
    ASSERT_EQ(utinydb_validate_file(dup), UTINYDB_ERR_INVALID, "dup id");

    /* a real saved file validates */
    UTinyDB *db = utinydb_open(ok);
    ASSERT_NOT_NULL(db, "open target");
    UCollection *c = utinydb_collection(db, "t");
    UDoc *d = udoc_new(); udoc_set_str(d, "k", "v");
    ucol_insert(c, d); udoc_free(d);
    ASSERT_EQ(utinydb_save(db), 1, "save");
    ASSERT_EQ(utinydb_validate_file(ok), UTINYDB_OK, "valid saved file");
    utinydb_close(db);

    remove(ok); remove(bad); remove(empty); remove(newer); remove(dup);
}

static void test_save_as_switches_path(void)
{
    const char *p1 = "/tmp/utinydb_sa_1.json";
    const char *p2 = "/tmp/utinydb_sa_2.json";
    remove(p1); remove(p2);

    UTinyDB *db = utinydb_open(p1);
    ASSERT_NOT_NULL(db, "open p1");
    ASSERT(strcmp(utinydb_path(db), p1) == 0, "path p1");
    UCollection *c = utinydb_collection(db, "t");
    UDoc *d = udoc_new(); udoc_set_str(d, "k", "v");
    ucol_insert(c, d); udoc_free(d);

    ASSERT_EQ(utinydb_save(db), 1, "save p1");
    ASSERT_EQ(utinydb_save_as(db, p2), 1, "save_as p2");
    ASSERT(strcmp(utinydb_path(db), p2) == 0, "path switched");
    ASSERT_EQ(utinydb_is_dirty(db), 0, "clean after save_as");
    ASSERT_EQ(utinydb_save_as(db, NULL), 0, "NULL path");
    ASSERT_EQ(utinydb_last_error(db), UTINYDB_ERR_NULL, "err null");

    /* p2 exists with the data */
    UTinyDB *chk = utinydb_open(p2);
    ASSERT_NOT_NULL(chk, "open p2");
    ASSERT_EQ((int)ucol_count(utinydb_collection(chk, "t")), 1, "data there");
    utinydb_close(chk);

    /* export does NOT change the path */
    const char *p3 = "/tmp/utinydb_sa_3.json";
    remove(p3);
    ASSERT_EQ(utinydb_export(db, p3), 1, "export");
    ASSERT(strcmp(utinydb_path(db), p2) == 0, "export keeps path");
    ASSERT_EQ(utinydb_export(db, NULL), 0, "export NULL");
    utinydb_close(db);
    remove(p1); remove(p2); remove(p3);
}

static void test_close_returns_save_status(void)
{
    const char *p = "/tmp/utinydb_close.json";
    remove(p);
    UTinyDB *db = utinydb_open(p);
    ASSERT_NOT_NULL(db, "open");
    UCollection *c = utinydb_collection(db, "t");
    UDoc *d = udoc_new(); udoc_set_str(d, "k", "v");
    ucol_insert(c, d); udoc_free(d);
    /* auto_save=1 already persisted; dirty=0 -> close skips save -> 1 */
    ASSERT_EQ(utinydb_close(db), 1, "clean close");
    ASSERT_EQ(utinydb_close(NULL), 1, "NULL close");

    /* dirty + auto_save off: close must save */
    db = utinydb_open_opts(p, 1, 0);
    ASSERT_NOT_NULL(db, "reopen");
    c = utinydb_collection(db, "t");
    d = udoc_new(); udoc_set_int(d, "n", 2);
    ucol_insert(c, d); udoc_free(d);
    ASSERT_EQ(utinydb_is_dirty(db), 1, "dirty");
    ASSERT_EQ(utinydb_close(db), 1, "close saved");
    remove(p);
}

static void test_path_and_memory(void)
{
    UTinyDB *mem = utinydb_memory();
    ASSERT_EQ(utinydb_is_memory(mem), 1, "is memory");
    ASSERT(utinydb_path(mem) == NULL, "no path");
    ASSERT_EQ(utinydb_is_memory(NULL), 1, "NULL counts as memory");
    ASSERT(utinydb_path(NULL) == NULL, "NULL path");
    utinydb_close(mem);

    const char *p = "/tmp/utinydb_path.json";
    remove(p);
    UTinyDB *db = utinydb_open(p);
    ASSERT_EQ(utinydb_is_memory(db), 0, "not memory");
    ASSERT(strcmp(utinydb_path(db), p) == 0, "path");
    utinydb_close(db);
    remove(p);
}
