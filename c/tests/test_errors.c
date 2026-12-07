/*
 * test_errors.c — error codes, atomic save, _meta format, _id policy
 * (transversal TDL tasks)
 */

static void test_strerror(void)
{
    ASSERT(strcmp(utinydb_strerror(UTINYDB_OK), "success") == 0, "strerror OK");
    ASSERT(utinydb_strerror(UTINYDB_ERR_IO) != NULL, "strerror IO");
    ASSERT(utinydb_strerror(UTINYDB_ERR_JSON) != NULL, "strerror JSON");
    ASSERT(utinydb_strerror(UTINYDB_ERR_INVALID) != NULL, "strerror INVALID");
    ASSERT(utinydb_strerror(UTINYDB_ERR_VERSION) != NULL, "strerror VERSION");
    ASSERT(utinydb_strerror(9999) != NULL, "strerror unknown");
}

static void test_save_returns_status(void)
{
    const char *path = "/tmp/utinydb_test_save_status.json";
    uio_remove_file(path);

    UTinyDB *db = utinydb_open_opts(path, 1, 0);
    ASSERT_NOT_NULL(db, "db opened");
    ASSERT_EQ(utinydb_last_error(db), UTINYDB_OK, "no error initially");

    ASSERT_EQ(utinydb_save(db), 1, "save succeeds");
    ASSERT_EQ(utinydb_last_error(db), UTINYDB_OK, "no error after save");

    /* in-memory save is a no-op success */
    UTinyDB *mem = utinydb_memory();
    ASSERT_EQ(utinydb_save(mem), 1, "memory save ok");
    ASSERT_EQ(utinydb_last_error(mem), UTINYDB_OK, "memory save no error");
    utinydb_close(mem);

    utinydb_close(db);
    uio_remove_file(path);
    uio_remove_file("/tmp/utinydb_test_save_status.json.tmp");
}

static void test_save_is_atomic_no_tmp_left(void)
{
    const char *path = "/tmp/utinydb_test_atomic.json";
    uio_remove_file(path);

    UTinyDB *db = utinydb_open_opts(path, 1, 0);
    UCollection *users = utinydb_collection(db, "users");
    UDoc *d = udoc_new();
    udoc_set_str(d, "name", "Alice");
    ucol_insert(users, d);
    udoc_free(d);
    ASSERT_EQ(utinydb_save(db), 1, "save ok");
    utinydb_close(db);

    /* atomic writer removes its temp file */
    char tmp_path[256];
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", path);
    ASSERT(!uio_exists(tmp_path), "no .tmp left behind");
    ASSERT(uio_exists(path), "target file exists");

    uio_remove_file(path);
}

static void test_reload_returns_status(void)
{
    const char *path = "/tmp/utinydb_test_reload_status.json";
    uio_remove_file(path);

    UTinyDB *db = utinydb_open_opts(path, 1, 0);
    ASSERT_EQ(utinydb_reload(db), 1, "reload of missing file ok");
    ASSERT_EQ(utinydb_last_error(db), UTINYDB_OK, "no error");

    /* corrupt the file → reload fails with a JSON error */
    uio_write(path, "{ not json");
    ASSERT_EQ(utinydb_reload(db), 0, "reload of corrupt file fails");
    ASSERT_EQ(utinydb_last_error(db), UTINYDB_ERR_JSON, "JSON error code");
    ASSERT_EQ(utinydb_collection_count(db), 0, "db emptied after failed reload");
    ASSERT(utinydb_last_error(db) != UTINYDB_OK, "never silent");
    utinydb_clear_error(db);
    ASSERT_EQ(utinydb_last_error(db), UTINYDB_OK, "clear_error works");

    utinydb_close(db);
    uio_remove_file(path);
}

static void test_drop_reports_existence(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *users = utinydb_collection(db, "users");
    (void)users;

    ASSERT_EQ(utinydb_drop(db, "users"), 1, "drop existing → 1");
    ASSERT_EQ(utinydb_drop(db, "users"), 0, "drop missing → 0");
    ASSERT_EQ(utinydb_drop(db, NULL), 0, "drop NULL name → 0");
    ASSERT_EQ(utinydb_last_error(db), UTINYDB_ERR_NULL, "NULL sets error");
    utinydb_close(db);
}

static void test_open_invalid_json_returns_null(void)
{
    const char *path = "/tmp/utinydb_test_badjson.json";
    uio_write(path, "{{{");
    UTinyDB *db = utinydb_open(path);
    ASSERT_NULL(db, "invalid JSON → open fails");
    uio_remove_file(path);
}

static void test_open_newer_version_returns_null(void)
{
    const char *path = "/tmp/utinydb_test_newver.json";
    uio_write(path, "{\"_meta\": {\"version\": 99}, \"users\": []}");
    UTinyDB *db = utinydb_open(path);
    ASSERT_NULL(db, "newer format version → open fails");
    uio_remove_file(path);
}

static void test_open_duplicate_id_returns_null(void)
{
    const char *path = "/tmp/utinydb_test_dupid.json";
    uio_write(path, "{\"users\": [{\"_id\": 1, \"a\": 1}, {\"_id\": 1, \"a\": 2}]}");
    UTinyDB *db = utinydb_open(path);
    ASSERT_NULL(db, "duplicate _id → open fails");
    uio_remove_file(path);
}

static void test_open_bad_id_returns_null(void)
{
    const char *path = "/tmp/utinydb_test_badid.json";
    uio_write(path, "{\"users\": [{\"_id\": 0, \"a\": 1}]}");
    UTinyDB *db = utinydb_open(path);
    ASSERT_NULL(db, "_id 0 → open fails");
    uio_remove_file(path);
}

static void test_missing_id_repaired_on_load(void)
{
    const char *path = "/tmp/utinydb_test_repairid.json";
    uio_write(path, "{\"users\": [{\"name\": \"A\"}, {\"name\": \"B\"}]}");
    UTinyDB *db = utinydb_open(path);
    ASSERT_NOT_NULL(db, "missing _id is repaired, not fatal");
    UCollection *users = utinydb_collection(db, "users");
    ASSERT_EQ(ucol_count(users), 2, "2 docs loaded");
    UDoc *a = ucol_get(users, 1);
    UDoc *b = ucol_get(users, 2);
    ASSERT_NOT_NULL(a, "first repaired _id = 1");
    ASSERT_NOT_NULL(b, "second repaired _id = 2");
    /* next insert continues after the repaired ids */
    UDoc *d = udoc_new();
    udoc_set_str(d, "name", "C");
    UDoc *ins = ucol_insert(users, d);
    ASSERT_NOT_NULL(ins, "insert ok");
    ASSERT_EQ(udoc_id(ins), 3, "next_id continues at 3");
    udoc_free(d);
    utinydb_close(db);
    uio_remove_file(path);
}

static void test_meta_written_and_skipped(void)
{
    const char *path = "/tmp/utinydb_test_meta.json";
    uio_remove_file(path);

    UTinyDB *db = utinydb_open_opts(path, 1, 0);
    UCollection *users = utinydb_collection(db, "users");
    UDoc *d = udoc_new();
    udoc_set_str(d, "name", "Alice");
    ucol_insert(users, d);
    udoc_free(d);
    ASSERT_EQ(utinydb_save(db), 1, "save ok");
    utinydb_close(db);

    /* file starts with _meta */
    char *content = uio_read(path);
    ASSERT_NOT_NULL(content, "file readable");
    ASSERT(strstr(content, "\"_meta\"") != NULL, "_meta present");
    ASSERT(strstr(content, "\"version\"") != NULL, "version present");
    free(content);

    /* re-open: _meta is skipped, not treated as a collection */
    db = utinydb_open(path);
    ASSERT_NOT_NULL(db, "reopen ok");
    ASSERT_EQ(utinydb_collection_count(db), 1, "only 'users' collection");
    UCollection *users2 = utinydb_collection(db, "users");
    ASSERT_EQ(ucol_count(users2), 1, "doc survived");
    utinydb_close(db);

    uio_remove_file(path);
}

static void test_meta_reserved_name(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *col = utinydb_collection(db, "_meta");
    ASSERT_NULL(col, "_meta is reserved");
    ASSERT_EQ(utinydb_last_error(db), UTINYDB_ERR_INVALID, "INVALID error");
    UCollection *empty = utinydb_collection(db, "");
    ASSERT_NULL(empty, "empty name rejected");
    utinydb_close(db);
}

static void test_insert_ignores_user_id(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *users = utinydb_collection(db, "users");
    UDoc *d = udoc_new();
    udoc_set_int(d, "_id", 42);
    udoc_set_str(d, "name", "A");
    UDoc *ins = ucol_insert(users, d);
    ASSERT_NOT_NULL(ins, "insert ok");
    ASSERT_EQ(udoc_id(ins), 1, "user _id ignored, auto id used");
    ASSERT_EQ((int)udoc_get_int(ins, "_id"), 1, "_id field rewritten");
    ASSERT_NULL(ucol_get(users, 42), "id 42 does not exist");
    udoc_free(d);
    utinydb_close(db);
}

static void test_update_cannot_change_id(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *users = utinydb_collection(db, "users");
    UDoc *d = udoc_new();
    udoc_set_str(d, "name", "A");
    ucol_insert(users, d);
    udoc_free(d);

    UDoc *data = udoc_new();
    udoc_set_int(data, "_id", 99);
    udoc_set_str(data, "name", "B");
    int n = ucol_update(users, NULL, data);
    udoc_free(data);
    ASSERT_EQ(n, 1, "update matched");
    UDoc *got = ucol_get(users, 1);
    ASSERT_NOT_NULL(got, "doc still at id 1");
    ASSERT_EQ((int)udoc_get_int(got, "_id"), 1, "_id unchanged by update");
    ASSERT_NULL(ucol_get(users, 99), "id 99 does not exist");
    utinydb_close(db);
}

static void test_cross_language_meta_file(void)
{
    /* A file written by the Python/C++ implementations (with _meta) loads. */
    const char *path = "/tmp/utinydb_test_xlang.json";
    uio_write(path,
        "{\n"
        "  \"_meta\": {\"version\": 1, \"indexes\": {}},\n"
        "  \"users\": [\n"
        "    {\"_id\": 1, \"name\": \"Alice\"}\n"
        "  ]\n"
        "}\n");
    UTinyDB *db = utinydb_open(path);
    ASSERT_NOT_NULL(db, "foreign _meta file loads");
    UCollection *users = utinydb_collection(db, "users");
    ASSERT_EQ(ucol_count(users), 1, "1 doc");
    ASSERT_EQ(utinydb_collection_count(db), 1, "_meta not a collection");
    utinydb_close(db);
    uio_remove_file(path);
}
