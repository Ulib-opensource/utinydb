/*
 * test_persistence.c — JSON persistence tests
 */

static void test_save_and_reload(void)
{
    const char *path = "/tmp/utinydb_test_save.json";

    /* Write */
    {
        UTinyDB *db = utinydb_open_opts(path, 1, 0);
        UCollection *users = utinydb_collection(db, "users");

        UDoc *d = udoc_new();
        udoc_set_str(d, "name", "Alice");
        udoc_set_int(d, "age", 25);
        udoc_set_dbl(d, "score", 95.5);
        udoc_set_bool(d, "active", 1);
        ucol_insert(users, d);
        udoc_free(d);

        d = udoc_new();
        udoc_set_str(d, "name", "Bob");
        udoc_set_int(d, "age", 30);
        ucol_insert(users, d);
        udoc_free(d);

        utinydb_save(db);
        utinydb_close(db);
    }

    /* Read back */
    {
        UTinyDB *db = utinydb_open(path);
        UCollection *users = utinydb_collection(db, "users");

        ASSERT_EQ(ucol_count(users), 2, "reloaded 2 docs");

        UDoc *alice = ucol_get(users, 1);
        ASSERT_NOT_NULL(alice, "alice loaded");
        ASSERT(strcmp(udoc_get_str(alice, "name"), "Alice") == 0, "name Alice");
        ASSERT_EQ((int)udoc_get_int(alice, "age"), 25, "age 25");
        ASSERT(udoc_get_dbl(alice, "score") > 95.0, "score 95.5");
        ASSERT_EQ(udoc_get_bool(alice, "active"), 1, "active true");

        UDoc *bob = ucol_get(users, 2);
        ASSERT_NOT_NULL(bob, "bob loaded");
        ASSERT(strcmp(udoc_get_str(bob, "name"), "Bob") == 0, "name Bob");

        utinydb_close(db);
    }

    uio_remove_file(path);
}

static void test_auto_save(void)
{
    const char *path = "/tmp/utinydb_test_autosave.json";

    UTinyDB *db = utinydb_open_opts(path, 1, 1); /* auto_save=1 */
    UCollection *users = utinydb_collection(db, "users");

    UDoc *d = udoc_new();
    udoc_set_str(d, "name", "Alice");
    ucol_insert(users, d);
    udoc_free(d);

    /* File should exist now (auto-saved) */
    ASSERT(uio_exists(path), "file created by auto_save");
    utinydb_close(db);

    /* Verify content */
    db = utinydb_open(path);
    users = utinydb_collection(db, "users");
    ASSERT_EQ(ucol_count(users), 1, "auto-saved 1 doc");
    utinydb_close(db);

    uio_remove_file(path);
}

static void test_export(void)
{
    const char *path = "/tmp/utinydb_test_export.json";

    UTinyDB *db = utinydb_memory();
    UCollection *users = utinydb_collection(db, "users");

    UDoc *d = udoc_new();
    udoc_set_str(d, "name", "Alice");
    ucol_insert(users, d);
    udoc_free(d);

    int ok = utinydb_export(db, path);
    ASSERT_EQ(ok, 1, "export succeeded");
    ASSERT(uio_exists(path), "export file exists");
    utinydb_close(db);

    /* Verify */
    db = utinydb_open(path);
    users = utinydb_collection(db, "users");
    ASSERT_EQ(ucol_count(users), 1, "exported 1 doc");
    utinydb_close(db);

    uio_remove_file(path);
}

static void test_reload(void)
{
    const char *path = "/tmp/utinydb_test_reload.json";

    UTinyDB *db = utinydb_open_opts(path, 1, 0);
    UCollection *users = utinydb_collection(db, "users");

    UDoc *d = udoc_new();
    udoc_set_str(d, "name", "Alice");
    ucol_insert(users, d);
    udoc_free(d);
    utinydb_save(db);

    /* Modify manually via another db instance */
    {
        UTinyDB *db2 = utinydb_open_opts(path, 1, 0);
        UCollection *u2 = utinydb_collection(db2, "users");
        d = udoc_new();
        udoc_set_str(d, "name", "Bob");
        ucol_insert(u2, d);
        udoc_free(d);
        utinydb_save(db2);
        utinydb_close(db2);
    }

    /* Reload original */
    utinydb_reload(db);
    users = utinydb_collection(db, "users");
    ASSERT_EQ(ucol_count(users), 2, "reloaded 2 docs");
    utinydb_close(db);

    uio_remove_file(path);
}

static void test_in_memory(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *col = utinydb_collection(db, "test");

    UDoc *d = udoc_new();
    udoc_set_int(d, "x", 42);
    ucol_insert(col, d);
    udoc_free(d);

    ASSERT_EQ(ucol_count(col), 1, "in-memory works");
    utinydb_close(db);
}

static void test_json_special_chars(void)
{
    const char *path = "/tmp/utinydb_test_special.json";

    {
        UTinyDB *db = utinydb_open_opts(path, 1, 0);
        UCollection *col = utinydb_collection(db, "data");
        UDoc *d = udoc_new();
        udoc_set_str(d, "text", "line1\nline2\ttab \"quoted\" back\\slash");
        ucol_insert(col, d);
        udoc_free(d);
        utinydb_save(db);
        utinydb_close(db);
    }

    {
        UTinyDB *db = utinydb_open(path);
        UCollection *col = utinydb_collection(db, "data");
        UDoc *doc = ucol_get(col, 1);
        ASSERT_NOT_NULL(doc, "special chars doc loaded");
        const char *text = udoc_get_str(doc, "text");
        ASSERT_NOT_NULL(text, "text field exists");
        ASSERT(strstr(text, "line1\nline2") != NULL, "newline preserved");
        ASSERT(strstr(text, "\"quoted\"") != NULL, "quotes preserved");
        ASSERT(strstr(text, "back\\slash") != NULL, "backslash preserved");
        utinydb_close(db);
    }

    uio_remove_file(path);
}

static void test_null_values(void)
{
    const char *path = "/tmp/utinydb_test_null.json";

    {
        UTinyDB *db = utinydb_open_opts(path, 1, 0);
        UCollection *col = utinydb_collection(db, "data");
        UDoc *d = udoc_new();
        udoc_set_str(d, "name", "Alice");
        udoc_set_null(d, "email");
        ucol_insert(col, d);
        udoc_free(d);
        utinydb_save(db);
        utinydb_close(db);
    }

    {
        UTinyDB *db = utinydb_open(path);
        UCollection *col = utinydb_collection(db, "data");
        UDoc *doc = ucol_get(col, 1);
        ASSERT_NOT_NULL(doc, "null doc loaded");
        ASSERT_EQ((int)udoc_get_type(doc, "email"), (int)UTDB_NULL, "email is null");
        ASSERT(udoc_has(doc, "email"), "email field exists");
        utinydb_close(db);
    }

    uio_remove_file(path);
}
