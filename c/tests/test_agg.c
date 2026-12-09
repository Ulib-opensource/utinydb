/*
 * test_agg.c — upsert / distinct / group_by / aliases (feature parity
 * with the Python reference).
 */

static void test_upsert(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *c = utinydb_collection(db, "t");

    UDoc *q = udoc_new();
    udoc_set_str(q, "name", "Alice");
    UDoc *data = udoc_new();
    udoc_set_str(data, "name", "Alice");
    udoc_set_int(data, "age", 30);

    /* no match -> insert */
    UDoc *d1 = ucol_upsert(c, q, data);
    ASSERT_NOT_NULL(d1, "upsert inserts when no match");
    ASSERT_EQ((int)ucol_count(c), 1, "one doc");
    ASSERT_EQ(udoc_get_int(d1, "age"), 30, "inserted payload");

    /* match -> update in place */
    udoc_set_int(data, "age", 31);
    UDoc *d2 = ucol_upsert(c, q, data);
    ASSERT_NOT_NULL(d2, "upsert finds match");
    ASSERT_EQ((int)ucol_count(c), 1, "no duplicate created");
    ASSERT_EQ(udoc_id(d1), udoc_id(d2), "same id");
    ASSERT_EQ(udoc_get_int(d2, "age"), 31, "payload applied");
    ASSERT_EQ(udoc_get_int(d2, "name") == 0 &&
              strcmp(udoc_get_str(d2, "name"), "Alice") == 0, 1,
              "name untouched");

    udoc_free(q);
    udoc_free(data);
    utinydb_close(db);
}

static void test_distinct(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *c = utinydb_collection(db, "t");
    const char *roles[] = {"admin", "user", "admin", "user", "guest"};
    for (int i = 0; i < 5; i++) {
        UDoc *d = udoc_new();
        udoc_set_str(d, "role", roles[i]);
        if (i == 4) udoc_set_int(d, "age", 1);   /* no role on last? no: has role */
        ucol_insert(c, d);
        udoc_free(d);
    }
    /* one doc without the field */
    UDoc *d = udoc_new();
    udoc_set_int(d, "age", 9);
    ucol_insert(c, d);
    udoc_free(d);

    UVec *v = ucol_distinct(c, "role", NULL);
    ASSERT_EQ(uvec_size(v), 3, "three distinct roles");
    ASSERT(strcmp(((const UVal *)uvec_get(v, 0))->str_val, "admin") == 0,
           "first appearance order (1)");
    ASSERT(strcmp(((const UVal *)uvec_get(v, 1))->str_val, "user") == 0,
           "first appearance order (2)");
    ASSERT(strcmp(((const UVal *)uvec_get(v, 2))->str_val, "guest") == 0,
           "first appearance order (3)");
    for (int i = 0; i < uvec_size(v); i++)
        uval_free((UVal *)uvec_get(v, i));
    uvec_free(v);

    /* query filters the source docs */
    UDoc *q = udoc_new();
    udoc_set_str(q, "role", "admin");
    v = ucol_distinct(c, "role", q);
    ASSERT_EQ(uvec_size(v), 1, "filtered distinct");
    for (int i = 0; i < uvec_size(v); i++)
        uval_free((UVal *)uvec_get(v, i));
    uvec_free(v);
    udoc_free(q);
    utinydb_close(db);
}

static void test_group_by(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *c = utinydb_collection(db, "t");
    struct { const char *dept; long long salary; } rows[] = {
        {"eng", 100}, {"eng", 200}, {"sales", 50}, {"eng", 300},
    };
    for (size_t i = 0; i < sizeof rows / sizeof rows[0]; i++) {
        UDoc *d = udoc_new();
        udoc_set_str(d, "dept", rows[i].dept);
        udoc_set_int(d, "salary", rows[i].salary);
        ucol_insert(c, d);
        udoc_free(d);
    }

    UGroupOpts o;
    utinydb_group_opts_default(&o);
    o.with_count = 1;
    o.avg_field = "salary";
    o.sum_field = "salary";
    o.min_field = "salary";
    o.max_field = "salary";
    UVec *g = ucol_group_by(c, "dept", NULL, &o);
    ASSERT_EQ(uvec_size(g), 2, "two groups (first-appearance order)");

    UDoc *eng = *(UDoc *const *)uvec_get(g, 0);
    ASSERT(strcmp(udoc_get_str(eng, "dept"), "eng") == 0, "eng first");
    ASSERT_EQ(udoc_get_int(eng, "count"), 3, "eng count");
    ASSERT_EQ(udoc_get_int(eng, "sum_salary"), 600, "sum stays int");
    ASSERT_EQ(udoc_get_int(eng, "min_salary"), 100, "min");
    ASSERT_EQ(udoc_get_int(eng, "max_salary"), 300, "max");
    ASSERT(udoc_get_dbl(eng, "avg_salary") == 200.0, "avg");

    UDoc *sales = *(UDoc *const *)uvec_get(g, 1);
    ASSERT(strcmp(udoc_get_str(sales, "dept"), "sales") == 0, "sales second");
    ASSERT_EQ(udoc_get_int(sales, "count"), 1, "sales count");
    ASSERT_EQ(udoc_get_int(sales, "sum_salary"), 50, "sales sum");

    uvec_free_clone(g);

    /* no opts -> key-only rows */
    g = ucol_group_by(c, "dept", NULL, NULL);
    ASSERT_EQ(uvec_size(g), 2, "key-only groups");
    UDoc *r0 = *(UDoc *const *)uvec_get(g, 0);
    ASSERT_EQ(udoc_field_count(r0), 1, "single field row");
    uvec_free_clone(g);

    /* query filters */
    UDoc *q = udoc_new();
    udoc_set_str(q, "dept", "sales");
    g = ucol_group_by(c, "dept", q, &o);
    ASSERT_EQ(uvec_size(g), 1, "filtered group");
    uvec_free_clone(g);
    udoc_free(q);
    utinydb_close(db);
}

static void test_aliases(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *c = utinydb_collection(db, "t");
    for (int i = 0; i < 3; i++) {
        UDoc *d = udoc_new();
        udoc_set_int(d, "n", i);
        ucol_insert(c, d);
        udoc_free(d);
    }

    /* search == find */
    UDoc *q = udoc_new();
    udoc_set_int(q, "n", 1);
    UVec *r = ucol_search(c, q);
    ASSERT_EQ(uvec_size(r), 1, "search matches");
    uvec_free(r);
    udoc_free(q);

    /* to_list returns independent clones */
    UVec *list = ucol_to_list(c);
    ASSERT_EQ(uvec_size(list), 3, "to_list size");
    UDoc *first = *(UDoc *const *)uvec_get(list, 0);
    udoc_set_int(first, "n", 99);        /* mutate the copy */
    ASSERT_EQ(udoc_get_int(ucol_first(c), "n"), 0, "original untouched");
    uvec_free_clone(list);

    /* from_list == insert_many */
    UDoc *a = udoc_new();
    udoc_set_int(a, "n", 7);
    UDoc *b = udoc_new();
    udoc_set_int(b, "n", 8);
    const UDoc *batch[2] = {a, b};
    ASSERT_EQ(ucol_from_list(c, batch, 2), 2, "from_list inserts");
    ASSERT_EQ((int)ucol_count(c), 5, "count after from_list");
    udoc_free(a);
    udoc_free(b);

    /* truncate == clear */
    ASSERT_EQ(ucol_truncate(c), 1, "truncate removes");
    ASSERT_EQ((int)ucol_count(c), 0, "empty after truncate");
    ASSERT_EQ(ucol_truncate(c), 0, "truncate on empty = 0");
    utinydb_close(db);
}
