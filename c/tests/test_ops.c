/*
 * test_ops.c — atomic update operations (python operations.py parity).
 */

static void test_ops_increment_decrement(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *c = utinydb_collection(db, "t");
    UDoc *d = udoc_new();
    udoc_set_str(d, "name", "x");
    ucol_insert(c, d);
    udoc_free(d);

    UDoc *q = udoc_new();               /* match all */

    /* missing field starts at 0, int stays int */
    UOp ops[2];
    ops[0] = utinydb_op_increment("age", 1);
    ops[1] = utinydb_op_increment("score", 2.5);
    ASSERT_EQ(ucol_update_ops(c, q, ops, 2), 1, "two docs updated");
    UDoc *got = ucol_get(c, 1);
    ASSERT_EQ(udoc_get_int(got, "age"), 1, "missing increments from 0");
    ASSERT_EQ(udoc_get_type(got, "score"), UTDB_DOUBLE,
              "float amount -> double");

    /* int + int stays int; decrement */
    ops[0] = utinydb_op_increment("age", 4);
    ops[1] = utinydb_op_decrement("age", 2);
    ASSERT_EQ(ucol_update_ops(c, q, ops, 2), 1, "update 2");
    ASSERT_EQ(udoc_get_int(got, "age"), 3, "1+4-2 = 3, still int");

    udoc_free(q);
    utinydb_close(db);
}

static void test_ops_set_unset(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *c = utinydb_collection(db, "t");
    UDoc *d = udoc_new();
    udoc_set_int(d, "n", 1);
    ucol_insert(c, d);
    udoc_free(d);

    UDoc *q = udoc_new();
    UOp ops[2];
    ops[0] = utinydb_op_set("role", uval_str("admin"));
    ops[1] = utinydb_op_unset("n");
    ASSERT_EQ(ucol_update_ops(c, q, ops, 2), 1, "set+unset");
    UDoc *got = ucol_get(c, 1);
    ASSERT(strcmp(udoc_get_str(got, "role"), "admin") == 0, "set applied");
    ASSERT(!udoc_has(got, "n"), "unset removed");
    utinydb_op_free(&ops[0]);
    udoc_free(q);
    utinydb_close(db);
}

static void test_ops_push_pull_add(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *c = utinydb_collection(db, "t");
    UDoc *d = udoc_new();
    udoc_set_int(d, "n", 1);
    ucol_insert(c, d);
    udoc_free(d);
    UDoc *q = udoc_new();

    /* push on missing field creates the list */
    UOp op = utinydb_op_push("tags", uval_str("a"));
    ASSERT_EQ(ucol_update_ops(c, q, &op, 1), 1, "push create");
    utinydb_op_free(&op);
    UDoc *got = ucol_get(c, 1);
    ASSERT_EQ(udoc_get_type(got, "tags"), UTDB_ARRAY, "array created");

    op = utinydb_op_push("tags", uval_str("b"));
    ucol_update_ops(c, q, &op, 1);
    utinydb_op_free(&op);
    op = utinydb_op_push("tags", uval_str("a"));
    ucol_update_ops(c, q, &op, 1);      /* dup allowed, like python */
    utinydb_op_free(&op);
    const UVal *arr = NULL;
    for (size_t i = 0; i < udoc_field_count(got); i++) {
        const UField *f = udoc_field_at(got, i);
        if (strcmp(f->key, "tags") == 0) arr = &f->value;
    }
    ASSERT_NOT_NULL((void *)arr, "tags field");
    ASSERT_EQ(uvec_size(arr->arr_val), 3, "push appends dup");

    /* add_to_set dedups */
    op = utinydb_op_add_to_set("tags", uval_str("b"));
    ucol_update_ops(c, q, &op, 1);
    utinydb_op_free(&op);
    ASSERT_EQ(uvec_size(arr->arr_val), 3, "add_to_set skips existing");
    op = utinydb_op_add_to_set("tags", uval_str("c"));
    ucol_update_ops(c, q, &op, 1);
    utinydb_op_free(&op);
    ASSERT_EQ(uvec_size(arr->arr_val), 4, "add_to_set appends new");

    /* pull removes ALL equals, keeps order */
    op = utinydb_op_pull("tags", uval_str("a"));
    ucol_update_ops(c, q, &op, 1);
    utinydb_op_free(&op);
    ASSERT_EQ(uvec_size(arr->arr_val), 2, "pull removed both a");
    /* array was rebuilt? arr pointer may be stale after ops — refetch */
    arr = NULL;
    got = ucol_get(c, 1);
    for (size_t i = 0; i < udoc_field_count(got); i++) {
        const UField *f = udoc_field_at(got, i);
        if (strcmp(f->key, "tags") == 0) arr = &f->value;
    }
    ASSERT_EQ(uvec_size(arr->arr_val), 2, "b, c after pull of a");
    ASSERT(strcmp(((const UVal *)uvec_get(arr->arr_val, 0))->str_val,
                  "b") == 0, "order kept (0)");
    ASSERT(strcmp(((const UVal *)uvec_get(arr->arr_val, 1))->str_val,
                  "c") == 0, "order kept (1)");

    udoc_free(q);
    utinydb_close(db);
}

static void test_ops_min_max_toggle(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *c = utinydb_collection(db, "t");
    UDoc *d = udoc_new();
    udoc_set_int(d, "n", 10);
    udoc_set_bool(d, "flag", 1);
    ucol_insert(c, d);
    udoc_free(d);
    UDoc *q = udoc_new();

    UOp op = utinydb_op_min("n", uval_int(5));
    ucol_update_ops(c, q, &op, 1);
    utinydb_op_free(&op);
    UDoc *got = ucol_get(c, 1);
    ASSERT_EQ(udoc_get_int(got, "n"), 5, "min replaces greater");

    op = utinydb_op_min("n", uval_int(7));
    ucol_update_ops(c, q, &op, 1);
    utinydb_op_free(&op);
    ASSERT_EQ(udoc_get_int(got, "n"), 5, "min keeps smaller");

    op = utinydb_op_max("n", uval_int(8));
    ucol_update_ops(c, q, &op, 1);
    utinydb_op_free(&op);
    ASSERT_EQ(udoc_get_int(got, "n"), 8, "max replaces smaller");

    op = utinydb_op_max("missing", uval_int(3));
    ucol_update_ops(c, q, &op, 1);
    utinydb_op_free(&op);
    ASSERT_EQ(udoc_get_int(got, "missing"), 3, "max fills missing");

    op = utinydb_op_toggle("flag");
    ucol_update_ops(c, q, &op, 1);
    ASSERT_EQ(udoc_get_bool(got, "flag"), 0, "toggle flips true->false");
    op = utinydb_op_toggle("flag");
    ucol_update_ops(c, q, &op, 1);
    ASSERT_EQ(udoc_get_bool(got, "flag"), 1, "toggle flips back");
    op = utinydb_op_toggle("fresh");
    ucol_update_ops(c, q, &op, 1);
    ASSERT_EQ(udoc_get_bool(got, "fresh"), 1, "missing toggles to true");

    udoc_free(q);
    utinydb_close(db);
}

static void test_ops_timestamp_rename_remove(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *c = utinydb_collection(db, "t");
    UDoc *d = udoc_new();
    udoc_set_int(d, "old", 42);
    udoc_set_int(d, "gone", 1);
    ucol_insert(c, d);
    udoc_free(d);
    UDoc *q = udoc_new();

    UOp ops[3];
    ops[0] = utinydb_op_current_timestamp("seen_at");
    ops[1] = utinydb_op_rename_field("old", "renamed");
    ops[2] = utinydb_op_remove_field("gone");
    ASSERT_EQ(ucol_update_ops(c, q, ops, 3), 1, "three ops");
    UDoc *got = ucol_get(c, 1);

    const char *ts = udoc_get_str(got, "seen_at");
    ASSERT_NOT_NULL((void *)ts, "timestamp set");
    ASSERT(strlen(ts) >= 19 && strchr(ts, 'T') != NULL,
           "ISO-8601 shape");
    ASSERT_EQ(udoc_get_int(got, "renamed"), 42, "rename moved value");
    ASSERT(!udoc_has(got, "old"), "old name gone");
    ASSERT(!udoc_has(got, "gone"), "removed field gone");

    udoc_free(q);
    utinydb_close(db);
}

static void test_ops_id_immutable(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *c = utinydb_collection(db, "t");
    UDoc *d = udoc_new();
    udoc_set_int(d, "n", 1);
    ucol_insert(c, d);
    udoc_free(d);
    UDoc *q = udoc_new();

    UOp op = utinydb_op_set("_id", uval_int(99));
    ASSERT_EQ(ucol_update_ops(c, q, &op, 1), -1, "set _id rejected");
    utinydb_op_free(&op);
    ASSERT_EQ(utinydb_last_error(db), UTINYDB_ERR_CONSTRAINT,
              "constraint error code");
    ASSERT_EQ(udoc_get_int(ucol_get(c, 1), "n"), 1, "doc untouched");

    op = utinydb_op_increment("_id", 1);
    ASSERT_EQ(ucol_update_ops(c, q, &op, 1), -1, "inc _id rejected");

    op = utinydb_op_rename_field("_id", "id2");
    ASSERT_EQ(ucol_update_ops(c, q, &op, 1), -1, "rename _id rejected");
    ASSERT_EQ(udoc_id(ucol_get(c, 1)), 1, "id still 1");

    /* whole payload rejected before ANY op runs */
    UOp ops[2];
    ops[0] = utinydb_op_set("role", uval_str("admin"));
    ops[1] = utinydb_op_unset("_id");
    ASSERT_EQ(ucol_update_ops(c, q, ops, 2), -1, "mixed payload rejected");
    ASSERT(!udoc_has(ucol_get(c, 1), "role"), "first op not applied");
    utinydb_op_free(&ops[0]);

    udoc_free(q);
    utinydb_close(db);
}

static void test_ops_update_by_id(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *c = utinydb_collection(db, "t");
    UDoc *d = udoc_new();
    udoc_set_int(d, "n", 1);
    ucol_insert(c, d);
    udoc_free(d);

    UOp op = utinydb_op_increment("n", 10);
    ASSERT_EQ(ucol_update_by_id_ops(c, 1, &op, 1), 1, "by id ok");
    ASSERT_EQ(udoc_get_int(ucol_get(c, 1), "n"), 11, "applied");
    ASSERT_EQ(ucol_update_by_id_ops(c, 42, &op, 1), 0, "missing id");
    utinydb_close(db);
}
