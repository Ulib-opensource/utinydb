/*
 * test_doc.c — UDoc tests (types, getters, setters)
 */

static void test_doc_types(void)
{
    UDoc *doc = udoc_new();
    udoc_set_str(doc, "name", "Alice");
    udoc_set_int(doc, "age", 25);
    udoc_set_dbl(doc, "score", 95.5);
    udoc_set_bool(doc, "active", 1);
    udoc_set_null(doc, "email");

    ASSERT(strcmp(udoc_get_str(doc, "name"), "Alice") == 0, "str getter");
    ASSERT_EQ((int)udoc_get_int(doc, "age"), 25, "int getter");
    ASSERT(udoc_get_dbl(doc, "score") > 95.0, "dbl getter");
    ASSERT_EQ(udoc_get_bool(doc, "active"), 1, "bool getter");
    ASSERT_EQ((int)udoc_get_type(doc, "email"), (int)UTDB_NULL, "null type");

    udoc_free(doc);
}

static void test_doc_has(void)
{
    UDoc *doc = udoc_new();
    udoc_set_str(doc, "name", "Alice");

    ASSERT_EQ(udoc_has(doc, "name"), 1, "has name");
    ASSERT_EQ(udoc_has(doc, "nope"), 0, "no nope");

    udoc_free(doc);
}

static void test_doc_clone(void)
{
    UDoc *doc = udoc_new();
    udoc_set_str(doc, "name", "Alice");
    udoc_set_int(doc, "age", 25);
    doc->_id = 42;

    UDoc *clone = udoc_clone(doc);
    ASSERT_NOT_NULL(clone, "clone not null");
    ASSERT(strcmp(udoc_get_str(clone, "name"), "Alice") == 0, "clone name");
    ASSERT_EQ((int)udoc_get_int(clone, "age"), 25, "clone age");
    ASSERT_EQ(udoc_id(clone), 42, "clone id");

    /* Mutating clone doesn't affect original */
    udoc_set_str(clone, "name", "Bob");
    ASSERT(strcmp(udoc_get_str(doc, "name"), "Alice") == 0, "original unchanged");

    udoc_free(doc);
    udoc_free(clone);
}

static void test_doc_remove_field(void)
{
    UDoc *doc = udoc_new();
    udoc_set_str(doc, "name", "Alice");
    udoc_set_int(doc, "age", 25);
    udoc_set_str(doc, "role", "admin");

    ASSERT_EQ(udoc_field_count(doc), 3, "3 fields");
    udoc_remove_field(doc, "age");
    ASSERT_EQ(udoc_field_count(doc), 2, "2 fields after remove");
    ASSERT_EQ(udoc_has(doc, "age"), 0, "age removed");
    ASSERT_EQ(udoc_has(doc, "name"), 1, "name still there");
    ASSERT_EQ(udoc_has(doc, "role"), 1, "role still there");

    udoc_free(doc);
}

static void test_doc_overwrite(void)
{
    UDoc *doc = udoc_new();
    udoc_set_str(doc, "name", "Alice");
    udoc_set_str(doc, "name", "Bob");

    ASSERT(strcmp(udoc_get_str(doc, "name"), "Bob") == 0, "overwrite works");
    ASSERT_EQ(udoc_field_count(doc), 1, "still 1 field");

    udoc_free(doc);
}

static void test_doc_default_values(void)
{
    UDoc *doc = udoc_new();

    ASSERT(udoc_get_str(doc, "missing") == NULL, "missing str is NULL");
    ASSERT_EQ((int)udoc_get_int(doc, "missing"), 0, "missing int is 0");
    ASSERT(udoc_get_dbl(doc, "missing") == 0.0, "missing dbl is 0.0");
    ASSERT_EQ(udoc_get_bool(doc, "missing"), 0, "missing bool is 0");

    udoc_free(doc);
}
