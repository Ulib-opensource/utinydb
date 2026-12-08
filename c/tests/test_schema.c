/* Schema + light foreign keys (python test_schema_constraints.py). */
#include "utinydb.h"

#include <stdio.h>
#include <string.h>

/* CK = constraint-check: feeds utest's per-TEST pass/fail */
#define CK(cond)                                                      \
    do {                                                              \
        if (!(cond)) {                                                \
            utest_current_failed = 1;                                 \
            printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__,          \
                   #cond);                                            \
        }                                                             \
    } while (0)

static int has_field(const UDoc *doc, const char *key)
{
    for (size_t i = 0; i < udoc_field_count(doc); i++)
        if (strcmp(udoc_field_at(doc, i)->key, key) == 0) return 1;
    return 0;
}

static int age_check(void *user, const UVal *v)
{
    (void)user;
    return v->type == UTDB_INT && v->int_val >= 0 &&
           v->int_val <= 150;
}

/* ---- required ---- */
static void test_required(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *users = utinydb_collection(db, "users");
    CK(ucol_schema_json(users,
        "{\"name\": {\"type\": \"str\", \"required\": true}}") == 0);

    UDoc *d = udoc_new();
    udoc_set_str(d, "name", "Alice");
    UDoc *ins = ucol_insert(users, d);
    CK(ins != NULL);
    udoc_free(d);

    UDoc *bad = udoc_new();
    udoc_set_int(bad, "age", 30);
    CK(ucol_insert(users, bad) == NULL);
    CK(utinydb_last_error(db) == UTINYDB_ERR_CONSTRAINT);
    udoc_free(bad);
    utinydb_close(db);
}

/* ---- type ---- */
static void test_type(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *users = utinydb_collection(db, "users");
    CK(ucol_schema_json(users, "{\"age\": \"int\"}") == 0);

    UDoc *d = udoc_new();
    udoc_set_int(d, "age", 30);
    CK(ucol_insert(users, d) != NULL);
    udoc_free(d);

    UDoc *bad = udoc_new();
    udoc_set_str(bad, "age", "old");
    CK(ucol_insert(users, bad) == NULL);
    CK(utinydb_last_error(db) == UTINYDB_ERR_CONSTRAINT);
    udoc_free(bad);
    utinydb_close(db);
}

/* ---- bool NOT accepted for int fields ---- */
static void test_bool_not_accepted_for_int(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *users = utinydb_collection(db, "users");
    CK(ucol_schema_json(users, "{\"age\": \"int\"}") == 0);

    UDoc *bad = udoc_new();
    udoc_set_bool(bad, "age", 1);
    CK(ucol_insert(users, bad) == NULL);
    CK(utinydb_last_error(db) == UTINYDB_ERR_CONSTRAINT);
    udoc_free(bad);
    utinydb_close(db);
}

/* ---- int accepted for double fields ---- */
static void test_int_accepted_for_float_field(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *users = utinydb_collection(db, "users");
    CK(ucol_schema_json(users, "{\"score\": \"double\"}") == 0);

    UDoc *d = udoc_new();
    udoc_set_int(d, "score", 5);
    CK(ucol_insert(users, d) != NULL);
    CK(ucol_count(users) == 1);
    udoc_free(d);
    utinydb_close(db);
}

/* ---- allowed values ("in") ---- */
static void test_allowed_values(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *users = utinydb_collection(db, "users");
    CK(ucol_schema_json(users,
        "{\"role\": {\"in\": [\"admin\", \"user\"]}}") == 0);

    UDoc *d = udoc_new();
    udoc_set_str(d, "role", "admin");
    CK(ucol_insert(users, d) != NULL);
    udoc_free(d);

    UDoc *bad = udoc_new();
    udoc_set_str(bad, "role", "god");
    CK(ucol_insert(users, bad) == NULL);
    CK(utinydb_last_error(db) == UTINYDB_ERR_CONSTRAINT);
    udoc_free(bad);
    utinydb_close(db);
}

/* ---- default applied on insert ---- */
static void test_default_applied_on_insert(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *users = utinydb_collection(db, "users");
    CK(ucol_schema_json(users,
        "{\"plan\": {\"type\": \"str\", \"default\": \"free\"}}") == 0);

    UDoc *d = udoc_new();
    udoc_set_str(d, "name", "A");
    UDoc *ins = ucol_insert(users, d);
    CK(ins != NULL);
    CK(strcmp(udoc_get_str(ins, "plan"), "free") == 0);
    udoc_free(d);
    utinydb_close(db);
}

/* ---- default NOT applied on update ---- */
static void test_default_not_applied_on_update(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *users = utinydb_collection(db, "users");

    UDoc *d = udoc_new();
    udoc_set_str(d, "name", "A");
    CK(ucol_insert(users, d) != NULL);   /* before schema exists */
    udoc_free(d);

    CK(ucol_schema_json(users,
        "{\"plan\": {\"type\": \"str\", \"default\": \"free\"}}") == 0);

    UDoc *q = udoc_new();
    udoc_set_str(q, "name", "A");
    UDoc *p = udoc_new();
    udoc_set_str(p, "name", "B");
    CK(ucol_update(users, q, p) == 1);
    udoc_free(q);
    udoc_free(p);

    UDoc *q2 = udoc_new();
    udoc_set_str(q2, "name", "B");
    UDoc *r = ucol_find_one(users, q2);
    CK(r != NULL);
    CK(!has_field(r, "plan"));           /* update never back-fills */
    udoc_free(q2);
    utinydb_close(db);
}

/* ---- check callable ---- */
static void test_check_function(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *users = utinydb_collection(db, "users");
    CK(ucol_schema_json(users, "{\"age\": \"int\"}") == 0);
    CK(ucol_schema_check(users, "age", age_check, NULL) == 0);

    UDoc *d = udoc_new();
    udoc_set_int(d, "age", 30);
    CK(ucol_insert(users, d) != NULL);
    udoc_free(d);

    UDoc *bad = udoc_new();
    udoc_set_int(bad, "age", 999);
    CK(ucol_insert(users, bad) == NULL);
    CK(utinydb_last_error(db) == UTINYDB_ERR_CONSTRAINT);
    udoc_free(bad);
    utinydb_close(db);
}

/* ---- validation on update ---- */
static void test_validation_on_update(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *users = utinydb_collection(db, "users");
    CK(ucol_schema_json(users, "{\"age\": \"int\"}") == 0);

    UDoc *d = udoc_new();
    udoc_set_int(d, "age", 30);
    CK(ucol_insert(users, d) != NULL);
    udoc_free(d);

    UDoc *q = udoc_new();
    udoc_set_int(q, "age", 30);
    UDoc *p = udoc_new();
    udoc_set_str(p, "age", "nope");
    CK(ucol_update(users, q, p) == -1);
    CK(utinydb_last_error(db) == UTINYDB_ERR_CONSTRAINT);
    udoc_free(q);
    udoc_free(p);
    utinydb_close(db);
}

/* ---- failed update leaves doc intact ---- */
static void test_failed_update_leaves_doc_intact(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *users = utinydb_collection(db, "users");
    CK(ucol_schema_json(users, "{\"age\": \"int\"}") == 0);

    UDoc *d = udoc_new();
    udoc_set_str(d, "name", "A");
    udoc_set_int(d, "age", 30);
    CK(ucol_insert(users, d) != NULL);
    udoc_free(d);

    UDoc *q = udoc_new();
    udoc_set_str(q, "name", "A");
    UDoc *p = udoc_new();
    udoc_set_str(p, "age", "bad");
    CK(ucol_update(users, q, p) == -1);
    udoc_free(q);
    udoc_free(p);

    UDoc *q2 = udoc_new();
    udoc_set_str(q2, "name", "A");
    UDoc *r = ucol_find_one(users, q2);
    CK(r != NULL);
    CK(udoc_get_type(r, "age") == UTDB_INT);
    CK(udoc_get_int(r, "age") == 30);    /* unchanged */
    udoc_free(q2);
    utinydb_close(db);
}

/* ---- session-level (schema_fields) ---- */
static void test_schema_is_session_level(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *users = utinydb_collection(db, "users");
    CK(ucol_schema_json(users,
        "{\"age\": {\"type\": \"int\", \"required\": true}}") == 0);

    const char *names[8];
    size_t n = ucol_schema_fields(users, names, 8);
    CK(n == 1);
    CK(strcmp(names[0], "age") == 0);

    /* same session, same collection object — schema still there */
    UCollection *again = utinydb_collection(db, "users");
    CK(again == users);
    CK(ucol_schema_fields(again, names, 8) == 1);
    utinydb_close(db);
}

/* ---- bad default rejected (python QueryError) ---- */
static void test_bad_default_rejected(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *users = utinydb_collection(db, "users");
    CK(ucol_schema_json(users,
        "{\"age\": {\"type\": \"int\", \"default\": \"not-int\"}}")
       == -1);
    CK(utinydb_last_error(db) == UTINYDB_ERR_INVALID);
    utinydb_close(db);
}

/* ---- FK: ok ---- */
static void test_fk_ok(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *teams = utinydb_collection(db, "teams");
    UDoc *t = udoc_new();
    udoc_set_str(t, "code", "t1");
    CK(ucol_insert(teams, t) != NULL);
    udoc_free(t);

    UCollection *players = utinydb_collection(db, "players");
    CK(ucol_foreign_key(players, "team", "teams", "code") == 0);

    UDoc *p = udoc_new();
    udoc_set_str(p, "name", "P");
    udoc_set_str(p, "team", "t1");
    CK(ucol_insert(players, p) != NULL);
    CK(ucol_count(players) == 1);
    udoc_free(p);
    utinydb_close(db);
}

/* ---- FK: missing ref ---- */
static void test_fk_missing_ref(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *teams = utinydb_collection(db, "teams");
    UDoc *t = udoc_new();
    udoc_set_str(t, "code", "t1");
    CK(ucol_insert(teams, t) != NULL);
    udoc_free(t);

    UCollection *players = utinydb_collection(db, "players");
    CK(ucol_foreign_key(players, "team", "teams", "code") == 0);

    UDoc *p = udoc_new();
    udoc_set_str(p, "name", "P");
    udoc_set_str(p, "team", "nope");
    CK(ucol_insert(players, p) == NULL);
    CK(utinydb_last_error(db) == UTINYDB_ERR_CONSTRAINT);
    udoc_free(p);
    utinydb_close(db);
}

/* ---- FK: None/absent -> no check ---- */
static void test_fk_none_allowed(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *players = utinydb_collection(db, "players");
    CK(ucol_foreign_key(players, "team", "teams", "code") == 0);

    UDoc *p = udoc_new();
    udoc_set_str(p, "name", "P");
    CK(ucol_insert(players, p) != NULL);   /* missing field ok */
    CK(ucol_count(players) == 1);
    udoc_free(p);
    utinydb_close(db);
}

/* ---- FK: default ref field is _id ---- */
static void test_fk_default_refs_id(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *teams = utinydb_collection(db, "teams");
    UDoc *t = udoc_new();
    udoc_set_str(t, "code", "t1");
    UDoc *team = ucol_insert(teams, t);
    CK(team != NULL);
    long long team_id = udoc_get_int(team, "_id");
    udoc_free(t);

    UCollection *players = utinydb_collection(db, "players");
    CK(ucol_foreign_key(players, "team_id", "teams", NULL) == 0);

    UDoc *p = udoc_new();
    udoc_set_str(p, "name", "P");
    udoc_set_int(p, "team_id", team_id);
    CK(ucol_insert(players, p) != NULL);
    udoc_free(p);

    UDoc *bad = udoc_new();
    udoc_set_str(bad, "name", "Q");
    udoc_set_int(bad, "team_id", 9999);
    CK(ucol_insert(players, bad) == NULL);
    CK(utinydb_last_error(db) == UTINYDB_ERR_CONSTRAINT);
    udoc_free(bad);
    utinydb_close(db);
}

/* ---- FK: validated on update ---- */
static void test_fk_validated_on_update(void)
{
    UTinyDB *db = utinydb_memory();
    UCollection *teams = utinydb_collection(db, "teams");
    UDoc *t = udoc_new();
    udoc_set_str(t, "code", "t1");
    CK(ucol_insert(teams, t) != NULL);
    udoc_free(t);

    UCollection *players = utinydb_collection(db, "players");
    CK(ucol_foreign_key(players, "team", "teams", "code") == 0);

    UDoc *p = udoc_new();
    udoc_set_str(p, "name", "P");
    udoc_set_str(p, "team", "t1");
    UDoc *ins = ucol_insert(players, p);
    CK(ins != NULL);
    long long id = udoc_get_int(ins, "_id");
    udoc_free(p);

    UDoc *upd = udoc_new();
    udoc_set_str(upd, "team", "ghost");
    CK(ucol_update_by_id(players, (int)id, upd) == -1);
    CK(utinydb_last_error(db) == UTINYDB_ERR_CONSTRAINT);
    udoc_free(upd);
    utinydb_close(db);
}

