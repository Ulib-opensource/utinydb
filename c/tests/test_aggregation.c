/*
 * test_aggregation.c — Aggregation tests
 */

static void test_count(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *users = utinydb_collection(db, "users");

    ASSERT_EQ(ucol_count(users), 0, "empty count");

    UDoc *d = udoc_new(); udoc_set_str(d, "name", "A"); ucol_insert(users, d); udoc_free(d);
    d = udoc_new(); udoc_set_str(d, "name", "B"); ucol_insert(users, d); udoc_free(d);

    ASSERT_EQ(ucol_count(users), 2, "count 2");
    utinydb_close(db);
}

static void test_exists(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *users = utinydb_collection(db, "users");

    UDoc *d = udoc_new();
    udoc_set_str(d, "name", "Alice");
    ucol_insert(users, d);
    udoc_free(d);

    UDoc *q = udoc_new();
    udoc_set_str(q, "name", "Alice");
    ASSERT_EQ(ucol_exists(users, q), 1, "exists Alice");

    udoc_set_str(q, "name", "ZZZ");
    ASSERT_EQ(ucol_exists(users, q), 0, "not exists ZZZ");

    udoc_free(q);
    utinydb_close(db);
}

static void test_min_max(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *users = utinydb_collection(db, "users");

    UDoc *d;
    d = udoc_new(); udoc_set_str(d, "name", "A"); udoc_set_int(d, "age", 25); ucol_insert(users, d); udoc_free(d);
    d = udoc_new(); udoc_set_str(d, "name", "B"); udoc_set_int(d, "age", 30); ucol_insert(users, d); udoc_free(d);
    d = udoc_new(); udoc_set_str(d, "name", "C"); udoc_set_int(d, "age", 22); ucol_insert(users, d); udoc_free(d);

    ASSERT_EQ((int)ucol_min_int(users, "age"), 22, "min age 22");
    ASSERT_EQ((int)ucol_max_int(users, "age"), 30, "max age 30");
    utinydb_close(db);
}

static void test_avg(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *users = utinydb_collection(db, "users");

    UDoc *d;
    d = udoc_new(); udoc_set_int(d, "age", 20); ucol_insert(users, d); udoc_free(d);
    d = udoc_new(); udoc_set_int(d, "age", 30); ucol_insert(users, d); udoc_free(d);
    d = udoc_new(); udoc_set_int(d, "age", 40); ucol_insert(users, d); udoc_free(d);

    double avg = ucol_avg(users, "age");
    ASSERT(avg > 29.9 && avg < 30.1, "avg age ~30");
    utinydb_close(db);
}

static void test_sum(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *users = utinydb_collection(db, "users");

    UDoc *d;
    d = udoc_new(); udoc_set_int(d, "score", 10); ucol_insert(users, d); udoc_free(d);
    d = udoc_new(); udoc_set_int(d, "score", 20); ucol_insert(users, d); udoc_free(d);
    d = udoc_new(); udoc_set_int(d, "score", 30); ucol_insert(users, d); udoc_free(d);

    ASSERT_EQ((int)ucol_sum_int(users, "score"), 60, "sum 60");
    utinydb_close(db);
}
