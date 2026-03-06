/*
 * test_crud.c — CRUD tests for UTinyDB
 */

/* ---- Insert ---- */

static void test_insert_simple(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *users = utinydb_collection(db, "users");

    UDoc *doc = udoc_new();
    udoc_set_str(doc, "name", "Alice");
    udoc_set_int(doc, "age", 25);
    UDoc *result = ucol_insert(users, doc);

    ASSERT_NOT_NULL(result, "insert returns doc");
    ASSERT_EQ(udoc_id(result), 1, "first id is 1");
    ASSERT_EQ(ucol_count(users), 1, "count is 1");

    udoc_free(doc);
    utinydb_close(db);
}

static void test_insert_auto_id(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *users = utinydb_collection(db, "users");

    UDoc *d1 = udoc_new();
    udoc_set_str(d1, "name", "A");
    UDoc *r1 = ucol_insert(users, d1);

    UDoc *d2 = udoc_new();
    udoc_set_str(d2, "name", "B");
    UDoc *r2 = ucol_insert(users, d2);

    ASSERT(udoc_id(r1) != udoc_id(r2), "distinct ids");
    ASSERT_EQ(ucol_count(users), 2, "count is 2");

    udoc_free(d1);
    udoc_free(d2);
    utinydb_close(db);
}

static void test_insert_many(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *users = utinydb_collection(db, "users");

    UDoc *d1 = udoc_new(); udoc_set_str(d1, "name", "A");
    UDoc *d2 = udoc_new(); udoc_set_str(d2, "name", "B");
    UDoc *d3 = udoc_new(); udoc_set_str(d3, "name", "C");
    const UDoc *docs[] = {d1, d2, d3};
    int n = ucol_insert_many(users, docs, 3);

    ASSERT_EQ(n, 3, "inserted 3");
    ASSERT_EQ(ucol_count(users), 3, "count is 3");

    udoc_free(d1); udoc_free(d2); udoc_free(d3);
    utinydb_close(db);
}

/* ---- Find ---- */

static void test_find_all(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *users = utinydb_collection(db, "users");

    UDoc *d = udoc_new(); udoc_set_str(d, "name", "A"); ucol_insert(users, d);
    udoc_free(d);
    d = udoc_new(); udoc_set_str(d, "name", "B"); ucol_insert(users, d);
    udoc_free(d);

    UVec *all = ucol_find_all(users);
    ASSERT_EQ(uvec_size(all), 2, "find_all returns 2");
    uvec_free(all);
    utinydb_close(db);
}

static void test_find_by_field(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *users = utinydb_collection(db, "users");

    UDoc *d = udoc_new();
    udoc_set_str(d, "name", "Alice");
    udoc_set_str(d, "role", "admin");
    ucol_insert(users, d);
    udoc_free(d);

    d = udoc_new();
    udoc_set_str(d, "name", "Bob");
    udoc_set_str(d, "role", "user");
    ucol_insert(users, d);
    udoc_free(d);

    UDoc *q = udoc_new();
    udoc_set_str(q, "role", "admin");
    UVec *results = ucol_find(users, q);
    ASSERT_EQ(uvec_size(results), 1, "found 1 admin");

    UDoc *found = *(UDoc **)uvec_get(results, 0);
    ASSERT(strcmp(udoc_get_str(found, "name"), "Alice") == 0, "found Alice");

    uvec_free(results);
    udoc_free(q);
    utinydb_close(db);
}

static void test_find_one(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *users = utinydb_collection(db, "users");

    UDoc *d = udoc_new();
    udoc_set_str(d, "name", "Alice");
    ucol_insert(users, d);
    udoc_free(d);

    UDoc *q = udoc_new();
    udoc_set_str(q, "name", "Alice");
    UDoc *found = ucol_find_one(users, q);
    ASSERT_NOT_NULL(found, "found Alice");

    udoc_set_str(q, "name", "ZZZ");
    UDoc *miss = ucol_find_one(users, q);
    ASSERT(miss == NULL, "ZZZ not found");

    udoc_free(q);
    utinydb_close(db);
}

static void test_get_by_id(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *users = utinydb_collection(db, "users");

    UDoc *d = udoc_new();
    udoc_set_str(d, "name", "Alice");
    UDoc *ins = ucol_insert(users, d);
    int id = udoc_id(ins);
    udoc_free(d);

    UDoc *got = ucol_get(users, id);
    ASSERT_NOT_NULL(got, "get by id");
    ASSERT(strcmp(udoc_get_str(got, "name"), "Alice") == 0, "correct doc");
    ASSERT(ucol_get(users, 999) == NULL, "get absent returns NULL");

    utinydb_close(db);
}

/* ---- Update ---- */

static void test_update(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *users = utinydb_collection(db, "users");

    UDoc *d = udoc_new();
    udoc_set_str(d, "name", "Alice");
    udoc_set_int(d, "age", 25);
    UDoc *ins = ucol_insert(users, d);
    udoc_free(d);

    UDoc *q = udoc_new();
    udoc_set_str(q, "name", "Alice");
    UDoc *data = udoc_new();
    udoc_set_int(data, "age", 26);

    int n = ucol_update(users, q, data);
    ASSERT_EQ(n, 1, "updated 1");
    ASSERT_EQ(udoc_get_int(ucol_get(users, udoc_id(ins)), "age"), 26, "age is 26");

    udoc_free(q);
    udoc_free(data);
    utinydb_close(db);
}

static void test_update_by_id(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *users = utinydb_collection(db, "users");

    UDoc *d = udoc_new();
    udoc_set_str(d, "name", "Alice");
    udoc_set_int(d, "age", 25);
    UDoc *ins = ucol_insert(users, d);
    udoc_free(d);

    UDoc *data = udoc_new();
    udoc_set_int(data, "age", 30);
    int ok = ucol_update_by_id(users, udoc_id(ins), data);
    ASSERT_EQ(ok, 1, "updated");
    ASSERT_EQ(udoc_get_int(ucol_get(users, udoc_id(ins)), "age"), 30, "age=30");

    udoc_free(data);
    utinydb_close(db);
}

/* ---- Delete ---- */

static void test_delete(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *users = utinydb_collection(db, "users");

    UDoc *d = udoc_new();
    udoc_set_str(d, "name", "Alice");
    ucol_insert(users, d);
    udoc_free(d);

    d = udoc_new();
    udoc_set_str(d, "name", "Bob");
    ucol_insert(users, d);
    udoc_free(d);

    UDoc *q = udoc_new();
    udoc_set_str(q, "name", "Alice");
    int n = ucol_delete(users, q);
    ASSERT_EQ(n, 1, "deleted 1");
    ASSERT_EQ(ucol_count(users), 1, "1 remaining");
    udoc_free(q);
    utinydb_close(db);
}

static void test_delete_by_id(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *users = utinydb_collection(db, "users");

    UDoc *d = udoc_new();
    udoc_set_str(d, "name", "Alice");
    UDoc *ins = ucol_insert(users, d);
    udoc_free(d);

    int ok = ucol_delete_by_id(users, udoc_id(ins));
    ASSERT_EQ(ok, 1, "deleted");
    ASSERT_EQ(ucol_count(users), 0, "empty");
    utinydb_close(db);
}

static void test_clear(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *users = utinydb_collection(db, "users");

    UDoc *d = udoc_new(); udoc_set_str(d, "name", "A"); ucol_insert(users, d); udoc_free(d);
    d = udoc_new(); udoc_set_str(d, "name", "B"); ucol_insert(users, d); udoc_free(d);

    ucol_clear(users);
    ASSERT_EQ(ucol_count(users), 0, "cleared");
    utinydb_close(db);
}

static void test_drop(void)
{
    UTinyDB *db = utinydb_memory();
    utinydb_collection(db, "users");
    ASSERT_EQ(utinydb_collection_count(db), 1, "1 collection");
    utinydb_drop(db, "users");
    ASSERT_EQ(utinydb_collection_count(db), 0, "0 collections");
    utinydb_close(db);
}
