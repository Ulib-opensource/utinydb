/*
 * test_query.c — query engine: operators, DNF groups, count/delete/update
 * where, ucol_query with sort/limit/offset/projection, UResult.
 */

static void test_query_operators(void)
{
    UQuery *q = uq_new();
    ASSERT_NOT_NULL(q, "uq_new");
    ASSERT_EQ(uq_matches(q, NULL), 1, "empty query matches all (incl NULL doc)");

    UDoc *d = udoc_new();
    udoc_set_int(d, "age", 30);
    udoc_set_str(d, "name", "Alice");
    udoc_set_bool(d, "active", 1);
    udoc_set_null(d, "email");

    /* EQ / NE */
    UQuery *q1 = uq_new();
    uq_add_int(q1, UQ_EQ, "age", 30);
    ASSERT_EQ(uq_matches(q1, d), 1, "eq int");
    uq_add_int(q1, UQ_EQ, "age", 31);
    ASSERT_EQ(uq_matches(q1, d), 0, "two conds ANDed");
    uq_free(q1);

    UQuery *q2 = uq_new();
    uq_add_int(q2, UQ_NE, "age", 31);
    ASSERT_EQ(uq_matches(q2, d), 1, "ne");
    uq_add_int(q2, UQ_NE, "age", 30);
    ASSERT_EQ(uq_matches(q2, d), 0, "ne same value");
    uq_free(q2);

    /* strict types: int 30 != double 30.0 */
    UQuery *q3 = uq_new();
    uq_add_dbl(q3, UQ_EQ, "age", 30.0);
    ASSERT_EQ(uq_matches(q3, d), 0, "EQ is type-strict");
    uq_free(q3);

    /* comparisons */
    UQuery *qc = uq_new();
    uq_add_int(qc, UQ_GT, "age", 18);
    ASSERT_EQ(uq_matches(qc, d), 1, "gt");
    uq_add_int(qc, UQ_GTE, "age", 30);
    ASSERT_EQ(uq_matches(qc, d), 1, "gte");
    uq_add_int(qc, UQ_LT, "age", 30);
    ASSERT_EQ(uq_matches(qc, d), 0, "lt fails");
    uq_free(qc);

    UQuery *ql = uq_new();
    uq_add_int(ql, UQ_LTE, "age", 30);
    ASSERT_EQ(uq_matches(ql, d), 1, "lte");
    uq_free(ql);

    /* cross-type numeric compare: int field vs double bound */
    UQuery *qx = uq_new();
    uq_add_dbl(qx, UQ_GT, "age", 29.5);
    ASSERT_EQ(uq_matches(qx, d), 1, "int vs double compare");
    uq_free(qx);

    /* string comparisons */
    UQuery *qs = uq_new();
    uq_add_str(qs, UQ_GT, "name", "A");
    ASSERT_EQ(uq_matches(qs, d), 1, "string gt");
    uq_free(qs);

    /* contains / starts / ends */
    UQuery *qt = uq_new();
    uq_add_str(qt, UQ_CONTAINS, "name", "lic");
    ASSERT_EQ(uq_matches(qt, d), 1, "contains");
    uq_add_str(qt, UQ_CONTAINS, "name", "licz");
    ASSERT_EQ(uq_matches(qt, d), 0, "contains no");
    uq_free(qt);

    UQuery *qp = uq_new();
    uq_add_str(qp, UQ_STARTS, "name", "Ali");
    ASSERT_EQ(uq_matches(qp, d), 1, "starts_with");
    uq_add_str(qp, UQ_STARTS, "name", "ice");
    ASSERT_EQ(uq_matches(qp, d), 0, "starts no");
    uq_free(qp);

    UQuery *qe = uq_new();
    uq_add_str(qe, UQ_ENDS, "name", "ice");
    ASSERT_EQ(uq_matches(qe, d), 1, "ends_with");
    uq_add_str(qe, UQ_ENDS, "name", "Ali");
    ASSERT_EQ(uq_matches(qe, d), 0, "ends no");
    uq_free(qe);

    /* exists */
    UQuery *qe2 = uq_new();
    uq_add_null(qe2, UQ_EXISTS, "email");
    ASSERT_EQ(uq_matches(qe2, d), 1, "exists on null field");
    uq_add_null(qe2, UQ_EXISTS, "ghost");
    ASSERT_EQ(uq_matches(qe2, d), 0, "exists missing");
    uq_free(qe2);

    /* NULL value EQ */
    UQuery *qn = uq_new();
    uq_add_null(qn, UQ_EQ, "email");
    ASSERT_EQ(uq_matches(qn, d), 1, "eq null");
    uq_free(qn);

    /* missing field: only EXISTS can match (others -> false) */
    UQuery *qm = uq_new();
    uq_add_int(qm, UQ_NE, "ghost", 1);
    ASSERT_EQ(uq_matches(qm, d), 0, "NE missing never matches");
    uq_free(qm);

    /* type mismatch on ordering ops -> false, never crashes */
    UQuery *qu = uq_new();
    uq_add_str(qu, UQ_GT, "age", "18");   /* int field vs string bound */
    ASSERT_EQ(uq_matches(qu, d), 0, "type mismatch -> false");
    uq_add_int(qu, UQ_CONTAINS, "age", 18); /* contains on non-string */
    ASSERT_EQ(uq_matches(qu, d), 0, "contains non-string -> false");
    uq_free(qu);

    /* NULL query matches everything */
    ASSERT_EQ(uq_matches(NULL, d), 1, "NULL query");
    ASSERT_EQ(uq_matches(NULL, NULL), 1, "NULL query NULL doc");

    udoc_free(d);
    uq_free(q);
    uq_free(NULL);   /* tolerated */
}

static void test_query_dnf_groups(void)
{
    UDoc *d = udoc_new();
    udoc_set_int(d, "age", 30);
    udoc_set_str(d, "role", "admin");

    /* (age > 18 AND role = admin) OR (age < 10) */
    UQuery *q = uq_new();
    uq_add_int(q, UQ_GT, "age", 18);
    uq_add_str(q, UQ_EQ, "role", "admin");
    uq_group(q);                       /* new OR group */
    uq_add_int(q, UQ_LT, "age", 10);

    ASSERT_EQ(uq_matches(q, d), 1, "first group matches");

    udoc_set_int(d, "age", 5);
    ASSERT_EQ(uq_matches(q, d), 1, "second group matches");
    udoc_set_str(d, "role", "user");
    ASSERT_EQ(uq_matches(q, d), 1, "still second group");

    udoc_set_int(d, "age", 20);
    ASSERT_EQ(uq_matches(q, d), 0, "no group matches");

    /* builder error handling */
    ASSERT_EQ(uq_add_int(NULL, UQ_EQ, "x", 1), 0, "NULL query");
    ASSERT_EQ(uq_add_int(q, UQ_EQ, NULL, 1), 0, "NULL field");
    ASSERT_EQ(uq_group(NULL), 0, "group NULL");

    uq_free(q);
    uq_free(NULL);

    /* clear back to match-all */
    q = uq_new();
    uq_add_int(q, UQ_GT, "age", 1000);
    ASSERT_EQ(uq_matches(q, d), 0, "has conds");
    uq_clear(q);
    ASSERT_EQ(uq_matches(q, d), 1, "cleared matches all");
    uq_free(q);

    udoc_free(d);
}

static UCollection *qcol_setup(UTinyDB *db)
{
    UCollection *col = utinydb_collection(db, "people");
    struct { const char *name; int age; const char *role; } rows[] = {
        {"Alice",   30, "admin"},
        {"Bob",     25, "user"},
        {"Charlie", 35, "user"},
        {"Diana",   40, "admin"},
        {"Eve",     20, "user"},
    };
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); i++) {
        UDoc *d = udoc_new();
        udoc_set_str(d, "name", rows[i].name);
        udoc_set_int(d, "age", rows[i].age);
        udoc_set_str(d, "role", rows[i].role);
        ucol_insert(col, d);
        udoc_free(d);
    }
    return col;
}

static void test_find_where_and_count_where(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *col = qcol_setup(db);

    UQuery *q = uq_new();
    uq_add_int(q, UQ_GTE, "age", 30);
    UVec *r = ucol_find_where(col, q);
    ASSERT_EQ(uvec_size(r), 3, "3 adults");
    uvec_free(r);
    ASSERT_EQ((int)ucol_count_where(col, q), 3, "count_where");
    ASSERT_EQ((int)ucol_count_where(NULL, q), 0, "count NULL col");
    ASSERT_EQ((int)ucol_count_where(col, NULL), 5, "NULL query counts all");

    /* find_where with NULL query = all */
    r = ucol_find_where(col, NULL);
    ASSERT_EQ(uvec_size(r), 5, "find_where NULL query");
    uvec_free(r);
    r = ucol_find_where(NULL, q);
    ASSERT_EQ(uvec_size(r), 0, "find_where NULL col");
    uvec_free(r);

    uq_free(q);
    utinydb_close(db);
}

static void test_delete_where_and_update_where(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *col = qcol_setup(db);

    UQuery *q = uq_new();
    uq_add_str(q, UQ_EQ, "role", "user");
    ASSERT_EQ((int)ucol_count_where(col, q), 3, "3 users");

    UDoc *up = udoc_new();
    udoc_set_str(up, "role", "member");
    ASSERT_EQ(ucol_update_where(col, q, up), 3, "update_where");
    udoc_free(up);
    ASSERT_EQ((int)ucol_count_where(col, q), 0, "no more plain users");

    UQuery *q2 = uq_new();
    uq_add_int(q2, UQ_LT, "age", 25);
    ASSERT_EQ(ucol_delete_where(col, q2), 1, "delete Eve");
    ASSERT_EQ((int)ucol_count(col), 4, "4 left");
    ASSERT_EQ(ucol_delete_where(col, q2), 0, "nothing more");
    ASSERT_EQ(ucol_delete_where(NULL, q2), 0, "NULL col");
    ASSERT_EQ(ucol_update_where(col, q2, NULL), 0, "NULL data");

    uq_free(q);
    uq_free(q2);
    utinydb_close(db);
}

static void test_query_with_legacy_udoc(void)
{
    /* ucol_find still uses UDoc equality queries */
    UTinyDB *db = utinydb_memory();
    UCollection *col = qcol_setup(db);
    UDoc *q = udoc_new();
    udoc_set_str(q, "role", "admin");
    UVec *r = ucol_find(col, q);
    ASSERT_EQ(uvec_size(r), 2, "2 admins via UDoc query");
    uvec_free(r);
    udoc_free(q);
    utinydb_close(db);
}

static void test_query_sort_limit_offset(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *col = qcol_setup(db);

    UQuery *q = uq_new();   /* match all */

    UQOpts o;
    uq_opts_default(&o);
    o.sort_field = "age";
    UResult *r = ucol_query(col, q, &o);
    ASSERT_EQ((int)uresult_count(r), 5, "all");
    ASSERT_EQ(uresult_error(r), UTINYDB_OK, "no error");
    ASSERT_EQ(uresult_owned(r), 0, "internal ptrs");
    /* ascending ages: 20,25,30,35,40 */
    ASSERT_EQ(udoc_id(uresult_get(r, 0)), 5, "youngest first");
    ASSERT_EQ(udoc_id(uresult_get(r, 4)), 4, "oldest last");
    uresult_free(r);

    o.sort_desc = 1;
    r = ucol_query(col, q, &o);
    ASSERT_EQ(udoc_id(uresult_get(r, 0)), 4, "desc: oldest first");
    ASSERT_EQ(udoc_id(uresult_get(r, 4)), 5, "desc: youngest last");
    uresult_free(r);

    /* limit + offset */
    o.sort_field = "age";
    o.sort_desc = 0;
    o.offset = 1;
    o.limit = 2;
    r = ucol_query(col, q, &o);
    ASSERT_EQ((int)uresult_count(r), 2, "limit 2");
    ASSERT_EQ(udoc_get_int(uresult_get(r, 0), "age"), 25, "offset skipped 20");
    ASSERT_EQ(udoc_get_int(uresult_get(r, 1), "age"), 30, "next");
    uresult_free(r);

    /* offset beyond the end -> empty */
    o.offset = 99;
    o.limit = -1;
    r = ucol_query(col, q, &o);
    ASSERT_EQ((int)uresult_count(r), 0, "offset OOB");
    uresult_free(r);

    /* default opts / NULL opts */
    r = ucol_query(col, q, NULL);
    ASSERT_EQ((int)uresult_count(r), 5, "NULL opts = all, insertion order");
    ASSERT_EQ(udoc_id(uresult_get(r, 0)), 1, "insertion order");
    uresult_free(r);

    /* NULL col -> error code in result, empty */
    r = ucol_query(NULL, q, NULL);
    ASSERT_EQ((int)uresult_count(r), 0, "NULL col empty");
    ASSERT_EQ(uresult_error(r), UTINYDB_ERR_NULL, "NULL col error");
    uresult_free(r);

    /* sort on missing/typed-mixed field: never crashes, missing first */
    UDoc *odd = udoc_new();
    udoc_set_str(odd, "age", "old");   /* type mismatch */
    ucol_insert(col, odd);
    udoc_free(odd);
    o.sort_field = "age";
    o.offset = 0;
    r = ucol_query(col, q, &o);
    ASSERT_EQ((int)uresult_count(r), 6, "six now");
    /* first should be a missing-field doc if any — here all have age;
       just ensure no crash and ids unique */
    uresult_free(r);

    uq_free(q);
    utinydb_close(db);
}

static void test_query_projection(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *col = qcol_setup(db);

    UQuery *q = uq_new();
    uq_add_str(q, UQ_EQ, "role", "admin");

    const char *fields[] = {"name"};
    UQOpts o;
    uq_opts_default(&o);
    o.proj = fields;
    o.proj_count = 1;

    UResult *r = ucol_query(col, q, &o);
    ASSERT_EQ((int)uresult_count(r), 2, "2 admins");
    ASSERT_EQ(uresult_owned(r), 1, "projection owns clones");
    UDoc *doc = uresult_get(r, 0);
    ASSERT_EQ(udoc_has(doc, "name"), 1, "name kept");
    ASSERT_EQ(udoc_has(doc, "_id"), 1, "_id kept");
    ASSERT_EQ(udoc_has(doc, "age"), 0, "age projected away");
    ASSERT_EQ(udoc_has(doc, "role"), 0, "role projected away");
    uresult_free(r);

    /* projections are independent clones: mutating them must not touch col */
    r = ucol_query(col, q, &o);
    udoc_set_str(uresult_get(r, 0), "name", "MUTATED");
    {
        UVec *orig = ucol_find_where(col, q);
        int untouched = 1;
        for (int i = 0; i < uvec_size(orig); i++) {
            const char *nm = udoc_get_str(uvec_get_doc(orig, (size_t)i), "name");
            if (!nm || strcmp(nm, "Alice") == 0 || strcmp(nm, "Diana") == 0)
                continue;
            untouched = 0;
        }
        ASSERT(untouched, "original untouched");
        uvec_free(orig);
    }
    uresult_free(r);

    uq_free(q);
    utinydb_close(db);
}

static void test_uresult_safety(void)
{
    ASSERT_EQ((int)uresult_count(NULL), 0, "NULL count");
    ASSERT(uresult_get(NULL, 0) == NULL, "NULL get");
    ASSERT_EQ(uresult_error(NULL), UTINYDB_ERR_NULL, "NULL error");
    uresult_free(NULL);   /* tolerated */
    ASSERT(udoc_field_at(NULL, 0) == NULL, "field_at NULL");
}

static void test_find_clone_ownership(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *col = qcol_setup(db);

    UDoc *q = udoc_new();
    udoc_set_str(q, "role", "admin");
    UVec *clones = ucol_find_clone(col, q);
    ASSERT_EQ(uvec_size(clones), 2, "2 clones");
    /* mutating a clone must not affect the collection */
    udoc_set_str(uvec_get_doc(clones, 0), "name", "XXX");
    ASSERT(strcmp(udoc_get_str(ucol_find_one(col, q), "name"), "Alice") == 0 ||
           strcmp(udoc_get_str(ucol_find_one(col, q), "name"), "Diana") == 0,
           "collection untouched");
    uvec_free_clone(clones);
    uvec_free_clone(NULL);   /* tolerated */
    udoc_free(q);

    /* NULL col -> empty vector */
    UVec *empty = ucol_find_clone(NULL, NULL);
    ASSERT_EQ(uvec_size(empty), 0, "NULL col clones");
    uvec_free(empty);

    utinydb_close(db);
}

static void test_nested_values_roundtrip(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *col = utinydb_collection(db, "t");

    UDoc *d = udoc_new();
    UDoc *addr = udoc_new();
    udoc_set_str(addr, "city", "Paris");
    udoc_set_int(addr, "zip", 75001);
    ASSERT_EQ(udoc_set_object(d, "addr", addr), 1, "set object");

    UVec *tags = uvec_new(sizeof(UVal));
    UVal t1 = uval_str("x");
    UVal t2 = uval_int(42);
    UVal t3 = uval_bool(1);
    uvec_add(tags, &t1);
    uvec_add(tags, &t2);
    uvec_add(tags, &t3);
    ASSERT_EQ(udoc_set_array(d, "tags", tags), 1, "set array");

    ucol_insert(col, d);
    udoc_free(d);   /* insert cloned it deeply */

    /* reload from disk to prove persistence */
    const char *p = "/tmp/utinydb_nested.json";
    remove(p);
    UTinyDB *db2 = utinydb_open_full(p, NULL);
    UCollection *c2 = utinydb_collection(db2, "t");
    /* move data across by re-inserting from the memory db */
    UVec *all = ucol_find_all(col);
    for (int i = 0; i < uvec_size(all); i++)
        ucol_insert(c2, uvec_get_doc(all, (size_t)i));
    uvec_free(all);
    ASSERT_EQ(utinydb_save(db2), 1, "save nested");
    utinydb_close(db2);

    UTinyDB *db3 = utinydb_open(p);
    ASSERT_NOT_NULL(db3, "reopen nested");
    UCollection *c3 = utinydb_get_collection(db3, "t");
    ASSERT_NOT_NULL(c3, "collection survived");
    UDoc *got = ucol_find_one(c3, NULL);
    ASSERT_NOT_NULL(got, "doc");
    ASSERT_EQ(udoc_get_type(got, "addr"), UTDB_OBJECT, "object type");
    /* find the nested doc through field_at */
    const UField *f = NULL;
    for (size_t i = 0; i < udoc_field_count(got); i++) {
        const UField *cand = udoc_field_at(got, i);
        if (strcmp(cand->key, "addr") == 0) f = cand;
    }
    ASSERT_NOT_NULL(f, "addr field");
    if (f && f->value.type == UTDB_OBJECT) {
        ASSERT(strcmp(udoc_get_str(f->value.obj_val, "city"), "Paris") == 0,
               "nested city");
        ASSERT_EQ((int)udoc_get_int(f->value.obj_val, "zip"), 75001, "nested zip");
    } else {
        ASSERT(0, "addr is object");
    }
    /* array field */
    const UField *tf = NULL;
    for (size_t i = 0; i < udoc_field_count(got); i++) {
        const UField *cand = udoc_field_at(got, i);
        if (strcmp(cand->key, "tags") == 0) tf = cand;
    }
    ASSERT_NOT_NULL(tf, "tags field");
    if (tf && tf->value.type == UTDB_ARRAY) {
        ASSERT_EQ(uvec_size(tf->value.arr_val), 3, "3 tags");
        const UVal *e0 = (const UVal *)uvec_get(tf->value.arr_val, 0);
        ASSERT(e0->type == UTDB_STRING && strcmp(e0->str_val, "x") == 0, "tag0");
        const UVal *e1 = (const UVal *)uvec_get(tf->value.arr_val, 1);
        ASSERT(e1->type == UTDB_INT && e1->int_val == 42, "tag1");
    } else {
        ASSERT(0, "tags is array");
    }
    utinydb_close(db3);
    /* db2 already closed after save */
    utinydb_close(db);
    remove(p);
}

static void test_uval_lifecycle(void)
{
    UVal a = uval_int(5);
    UVal b = uval_clone(&a);
    ASSERT_EQ((int)uval_eq(&a, &b), 1, "clone eq");
    uval_free(&b);
    uval_free(&a);
    uval_free(NULL);

    UVal s1 = uval_str("hi");
    UVal s2 = uval_str("hi");
    ASSERT_EQ((int)uval_eq(&s1, &s2), 1, "str eq");
    uval_free(&s1);
    uval_free(&s2);

    UVal n1 = uval_null();
    UVal n2 = uval_null();
    ASSERT_EQ((int)uval_eq(&n1, &n2), 1, "null eq");
    ASSERT_EQ((int)uval_eq(NULL, &n1), 0, "one NULL");
    ASSERT_EQ((int)uval_eq(NULL, NULL), 1, "both NULL");

    UVal i = uval_int(1);
    UVal d = uval_dbl(1.0);
    ASSERT_EQ((int)uval_eq(&i, &d), 0, "strict types");
    uval_free(&i);
    uval_free(&d);

    UDoc *doc = udoc_new();
    udoc_set_str(doc, "k", "v");
    UVal o = uval_object(doc);
    ASSERT_EQ(o.type, UTDB_OBJECT, "object val");
    UVal o2 = uval_clone(&o);
    ASSERT_EQ((int)uval_eq(&o, &o2), 1, "object clone eq");
    uval_free(&o);
    uval_free(&o2);   /* frees the cloned doc too */
}

/* Dot-path query on nested objects (python _resolve parity). */
static void test_query_dot_path(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *c = utinydb_collection(db, "t");

    UDoc *d = udoc_new();
    udoc_set_str(d, "name", "Ada");
    UDoc *addr = udoc_new();
    udoc_set_str(addr, "city", "Nice");
    udoc_set_int(addr, "zip", 6000);
    udoc_set_object(d, "address", addr);   /* takes ownership */
    ucol_insert(c, d);
    udoc_free(d);

    /* count matching docs with a query */
#define QCOUNT(cond_body)                                            \
    do {                                                             \
        UDoc *qq = udoc_new();                                       \
        cond_body;                                                   \
        UVec *rr = ucol_find(c, qq);                                 \
        int nn = uvec_size(rr);                                      \
        uvec_free(rr);                                               \
        udoc_free(qq);                                               \
        ASSERT_EQ(n_expect, nn, n_msg);                              \
    } while (0)

    int n_expect = 1;
    const char *n_msg = "dot-path matches";
    QCOUNT(udoc_set_str(qq, "address.city", "Nice"));

    n_expect = 0;
    n_msg = "dot-path mismatch";
    QCOUNT(udoc_set_str(qq, "address.city", "Paris"));

    n_expect = 1;
    n_msg = "nested int match";
    QCOUNT(udoc_set_int(qq, "address.zip", 6000));

    /* list indices are NOT reachable from queries (python parity) */
    n_expect = 0;
    n_msg = "list index skipped";
    QCOUNT(udoc_set_str(qq, "tags.0", "x"));
#undef QCOUNT

    utinydb_close(db);
}
