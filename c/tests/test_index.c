/* Index management + persistence (python test_index.py,
 * TestUniqueConstraint, nested-field + _meta tests). */
#include "utinydb.h"

#include <stdio.h>
#include <string.h>

#define CK(cond)                                                      \
    do {                                                              \
        if (!(cond)) {                                                \
            utest_current_failed = 1;                                 \
            printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__,          \
                   #cond);                                            \
        }                                                             \
    } while (0)

/* two docs: Alice / Bob with unique emails */
static UTinyDB *seed_db(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *users = utinydb_collection(db, "users");
    UDoc *a = udoc_new();
    udoc_set_str(a, "name", "Alice");
    udoc_set_int(a, "age", 25);
    udoc_set_str(a, "email", "a@mail.com");
    ucol_insert(users, a);
    udoc_free(a);
    UDoc *b = udoc_new();
    udoc_set_str(b, "name", "Bob");
    udoc_set_int(b, "age", 30);
    udoc_set_str(b, "email", "b@mail.com");
    ucol_insert(users, b);
    udoc_free(b);
    return db;
}

static void test_create_index(void)
{
    UTinyDB *db = seed_db();
    UCollection *users = utinydb_collection(db, "users");
    const char *fields[] = {"email"};
    CK(ucol_create_index(users, fields, 1) == 0);
    CK(ucol_indexes(users, NULL, 0) == 1);
    utinydb_close(db);
}

static void test_index_find(void)
{
    UTinyDB *db = seed_db();
    UCollection *users = utinydb_collection(db, "users");
    const char *fields[] = {"email"};
    CK(ucol_create_index(users, fields, 1) == 0);

    UDoc *cond = udoc_new();
    udoc_set_str(cond, "email", "a@mail.com");
    UVec *r = ucol_find(users, cond);
    CK(uvec_size(r) == 1);
    if (uvec_size(r) == 1) {
        UDoc *d = *(UDoc **)uvec_get(r, 0);
        CK(strcmp(udoc_get_str(d, "name"), "Alice") == 0);
    }
    uvec_free(r);
    udoc_free(cond);
    utinydb_close(db);
}

static void test_unique_index(void)
{
    UTinyDB *db = seed_db();
    UCollection *users = utinydb_collection(db, "users");
    const char *fields[] = {"email"};
    CK(ucol_create_unique_index(users, fields, 1) == 0);

    UDoc *dup = udoc_new();
    udoc_set_str(dup, "name", "Charlie");
    udoc_set_str(dup, "email", "a@mail.com");
    CK(ucol_insert(users, dup) == NULL);
    CK(utinydb_last_error(db) == UTINYDB_ERR_CONSTRAINT);
    CK(ucol_count(users) == 2);          /* nothing stored */
    udoc_free(dup);
    utinydb_close(db);
}

static void test_drop_index(void)
{
    UTinyDB *db = seed_db();
    UCollection *users = utinydb_collection(db, "users");
    const char *fields[] = {"email"};
    CK(ucol_create_index(users, fields, 1) == 0);
    CK(ucol_indexes(users, NULL, 0) == 1);
    CK(ucol_drop_index(users, fields, 1) == 0);
    CK(ucol_indexes(users, NULL, 0) == 0);
    utinydb_close(db);
}

static void test_composite_index(void)
{
    UTinyDB *db = seed_db();
    UCollection *users = utinydb_collection(db, "users");
    const char *fields[] = {"name", "age"};
    CK(ucol_create_index(users, fields, 2) == 0);
    CK(ucol_indexes(users, NULL, 0) == 1);
    utinydb_close(db);
}

static void test_index_same_results(void)
{
    UTinyDB *db = seed_db();
    UCollection *users = utinydb_collection(db, "users");

    UDoc *cond = udoc_new();
    udoc_set_str(cond, "email", "a@mail.com");
    UVec *r1 = ucol_find(users, cond);          /* without index */

    const char *fields[] = {"email"};
    CK(ucol_create_index(users, fields, 1) == 0);
    UVec *r2 = ucol_find(users, cond);          /* with index */

    CK(uvec_size(r1) == uvec_size(r2));
    if (uvec_size(r1) == 1 && uvec_size(r2) == 1) {
        UDoc *d1 = *(UDoc **)uvec_get(r1, 0);
        UDoc *d2 = *(UDoc **)uvec_get(r2, 0);
        CK(strcmp(udoc_get_str(d1, "name"),
                  udoc_get_str(d2, "name")) == 0);
    }
    uvec_free(r1);
    uvec_free(r2);
    udoc_free(cond);
    utinydb_close(db);
}

/* UniqueError IS-A ConstraintError — in C both are
 * UTINYDB_ERR_CONSTRAINT (documented mapping). */
static void test_unique_is_constraint_error(void)
{
    CK(UTINYDB_ERR_CONSTRAINT != UTINYDB_OK);
    /* creating a unique index on violating data reports the same
     * constraint code a schema violation would */
    UTinyDB *db = utinydb_memory();
    UCollection *users = utinydb_collection(db, "users");
    UDoc *a = udoc_new();
    udoc_set_str(a, "email", "x@y.z");
    ucol_insert(users, a);
    udoc_free(a);
    UDoc *b = udoc_new();
    udoc_set_str(b, "email", "x@y.z");
    ucol_insert(users, b);
    udoc_free(b);

    const char *fields[] = {"email"};
    CK(ucol_create_unique_index(users, fields, 1) == -1);
    CK(utinydb_last_error(db) == UTINYDB_ERR_CONSTRAINT);
    utinydb_close(db);
}

static void test_unique_index_on_existing_data(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *users = utinydb_collection(db, "users");
    UDoc *a = udoc_new();
    udoc_set_str(a, "email", "a@b.c");
    ucol_insert(users, a);
    udoc_free(a);
    UDoc *b = udoc_new();
    udoc_set_str(b, "email", "a@b.c");
    ucol_insert(users, b);
    udoc_free(b);

    const char *fields[] = {"email"};
    CK(ucol_create_unique_index(users, fields, 1) == -1);
    CK(utinydb_last_error(db) == UTINYDB_ERR_CONSTRAINT);
    CK(ucol_indexes(users, NULL, 0) == 0);   /* NOT stored (python) */
    utinydb_close(db);
}

static void test_unique_survives_reload(void)
{
    const char *path = "/tmp/utinydb_test_idx_reload.json";
    uio_remove_file(path);

    UTinyDB *db1 = utinydb_open_opts(path, 0, 0);
    UCollection *users = utinydb_collection(db1, "users");
    const char *fields[] = {"email"};
    CK(ucol_create_unique_index(users, fields, 1) == 0);
    UDoc *a = udoc_new();
    udoc_set_str(a, "email", "a@b.c");
    ucol_insert(users, a);
    udoc_free(a);
    CK(utinydb_save(db1) == 1);
    utinydb_close(db1);

    UTinyDB *db2 = utinydb_open(path);
    CK(db2 != NULL);
    if (db2) {
        UCollection *u2 = utinydb_collection(db2, "users");
        UIndexInfo info[4];
        size_t n = ucol_indexes(u2, info, 4);
        CK(n == 1);
        if (n == 1) {
            CK(info[0].unique == 1);
            CK(info[0].n_fields == 1);
            CK(strcmp(info[0].fields[0], "email") == 0);
        }
        /* unique still enforced after reload */
        UDoc *dup = udoc_new();
        udoc_set_str(dup, "email", "a@b.c");
        CK(ucol_insert(u2, dup) == NULL);
        CK(utinydb_last_error(db2) == UTINYDB_ERR_CONSTRAINT);
        udoc_free(dup);
        utinydb_close(db2);
    }
    uio_remove_file(path);
}

static void test_manual_unique_violation_detected_on_reload(void)
{
    const char *path = "/tmp/utinydb_test_idx_corrupt.json";
    uio_remove_file(path);

    /* hand-written file: duplicate emails + declared unique index */
    FILE *f = fopen(path, "wb");
    CK(f != NULL);
    if (f) {
        fputs("{\n"
              "  \"_meta\": {\n"
              "    \"version\": 1,\n"
              "    \"indexes\": {\n"
              "      \"users\": [\n"
              "        {\"fields\": [\"email\"], \"unique\": true}\n"
              "      ]\n"
              "    }\n"
              "  },\n"
              "  \"users\": [\n"
              "    {\"email\": \"a@b.c\", \"_id\": 1},\n"
              "    {\"email\": \"a@b.c\", \"_id\": 2}\n"
              "  ]\n"
              "}\n", f);
        fclose(f);
    }

    /* open must fail: UniqueError -> ConstraintError at load */
    UTinyDB *db = utinydb_open(path);
    CK(db == NULL);
    if (db) utinydb_close(db);
    uio_remove_file(path);
}

static void test_index_on_nested_field(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *users = utinydb_collection(db, "users");

    UDoc *a = udoc_new();
    udoc_set_str(a, "name", "Alice");
    UDoc *ca = udoc_new();
    udoc_set_int(ca, "views", 10);
    udoc_set_object(a, "counters", ca);   /* takes ownership */
    ucol_insert(users, a);
    udoc_free(a);

    UDoc *b = udoc_new();
    udoc_set_str(b, "name", "Bob");
    UDoc *cb = udoc_new();
    udoc_set_int(cb, "views", 10);
    udoc_set_object(b, "counters", cb);
    ucol_insert(users, b);
    udoc_free(b);

    const char *fields[] = {"counters.views"};
    CK(ucol_create_index(users, fields, 1) == 0);

    UDoc *cond = udoc_new();
    UDoc *sub = udoc_new();
    udoc_set_int(sub, "views", 10);
    udoc_set_object(cond, "counters", sub);
    UVec *r = ucol_find(users, cond);
    CK(uvec_size(r) == 2);              /* both docs */
    uvec_free(r);
    udoc_free(cond);
    utinydb_close(db);
}

static void test_export_includes_meta(void)
{
    const char *path = "/tmp/utinydb_test_idx_export.json";
    uio_remove_file(path);

    UTinyDB *db = utinydb_open_opts(path, 0, 0);
    UCollection *users = utinydb_collection(db, "users");
    const char *fields[] = {"name"};
    CK(ucol_create_index(users, fields, 1) == 0);
    UDoc *a = udoc_new();
    udoc_set_str(a, "name", "Alice");
    ucol_insert(users, a);
    udoc_free(a);
    CK(utinydb_save(db) == 1);
    utinydb_close(db);

    char *json = uio_read(path);
    CK(json != NULL);
    if (json) {
        CK(strstr(json, "\"_meta\"") != NULL);
        CK(strstr(json, "\"indexes\"") != NULL);
        CK(strstr(json, "\"users\"") != NULL);
        CK(strstr(json, "\"name\"") != NULL);
        CK(strstr(json, "\"unique\": false") != NULL);
        free(json);   /* uio buffer: libc free */
    }
    uio_remove_file(path);
}

static void test_import_merge_keeps_local(void)
{
    const char *src = "/tmp/utinydb_test_idx_src.json";
    uio_remove_file(src);

    /* source file: users with a doc, NO indexes */
    UTinyDB *sdb = utinydb_open_opts(src, 0, 0);
    UCollection *susers = utinydb_collection(sdb, "users");
    UDoc *a = udoc_new();
    udoc_set_str(a, "name", "Alice");
    ucol_insert(susers, a);
    udoc_free(a);
    CK(utinydb_save(sdb) == 1);
    utinydb_close(sdb);

    /* target keeps its own local index across the import */
    UTinyDB *db = utinydb_memory();
    UCollection *users = utinydb_collection(db, "users");
    const char *fields[] = {"name"};
    CK(ucol_create_index(users, fields, 1) == 0);
    CK(utinydb_import_from(db, src, UTINYDB_IMPORT_MERGE) == 0);

    UIndexInfo info[4];
    size_t n = ucol_indexes(users, info, 4);
    CK(n == 1);
    if (n == 1) {
        CK(info[0].unique == 0);
        CK(strcmp(info[0].fields[0], "name") == 0);
    }
    CK(ucol_count(users) == 1);
    utinydb_close(db);
    uio_remove_file(src);
}
