/*
 * test_schema.cpp — schema validation + light foreign keys
 * (python test_schema_constraints.py parity).
 *
 * Violations throw ConstraintError (python ConstraintError);
 * a bad default at declaration throws std::invalid_argument
 * (python QueryError).
 */

#include <stdexcept>

static int age_check_cpp(const Value &v)
{
    if (!std::holds_alternative<int64_t>(v)) return 0;
    int64_t x = std::get<int64_t>(v);
    return x >= 0 && x <= 150;
}

static void test_schema_required(void)
{
    auto db = Database::memory();
    auto &users = db->collection("users");
    users.schema({{"name", FieldSpec(ValType::String).require()}});

    Doc in;
    in.set_str("name", "Alice");
    users.insert(in);

    Doc bad;
    bad.set_int("age", 30);
    bool threw = false;
    try {
        users.insert(bad);
    } catch (const ConstraintError &) {
        threw = true;
    }
    ASSERT(threw, "missing required field rejected");
    ASSERT_EQ(users.count(), 1, "only Alice stored");
}

static void test_schema_type(void)
{
    auto db = Database::memory();
    auto &users = db->collection("users");
    users.schema({{"age", ValType::Int}});

    Doc in;
    in.set_int("age", 30);
    users.insert(in);

    Doc bad;
    bad.set_str("age", "old");
    bool threw = false;
    try {
        users.insert(bad);
    } catch (const ConstraintError &) {
        threw = true;
    }
    ASSERT(threw, "wrong type rejected");
}

static void test_schema_bool_not_accepted_for_int(void)
{
    auto db = Database::memory();
    auto &users = db->collection("users");
    users.schema({{"age", ValType::Int}});

    Doc bad;
    bad.set_bool("age", true);
    bool threw = false;
    try {
        users.insert(bad);
    } catch (const ConstraintError &) {
        threw = true;
    }
    ASSERT(threw, "bool rejected for int field");
}

static void test_schema_int_accepted_for_double_field(void)
{
    auto db = Database::memory();
    auto &users = db->collection("users");
    users.schema({{"score", ValType::Double}});

    Doc in;
    in.set_int("score", 5);      /* int OK for a double field */
    users.insert(in);
    ASSERT_EQ(users.count(), 1, "int accepted for double field");
}

static void test_schema_allowed_values(void)
{
    auto db = Database::memory();
    auto &users = db->collection("users");
    users.schema({{"role", FieldSpec().one_of({"admin", "user"})}});

    Doc in;
    in.set_str("role", "admin");
    users.insert(in);

    Doc bad;
    bad.set_str("role", "god");
    bool threw = false;
    try {
        users.insert(bad);
    } catch (const ConstraintError &) {
        threw = true;
    }
    ASSERT(threw, "value outside in-list rejected");
}

static void test_schema_default_applied_on_insert(void)
{
    auto db = Database::memory();
    auto &users = db->collection("users");
    users.schema(
        {{"plan", FieldSpec(ValType::String).with_default("free")}});

    Doc in;
    in.set_str("name", "A");
    Doc &out = users.insert(in);
    ASSERT(std::string(out.get_str("plan")) == "free",
           "default applied on insert");
}

static void test_schema_default_not_applied_on_update(void)
{
    auto db = Database::memory();
    auto &users = db->collection("users");

    Doc in;
    in.set_str("name", "A");
    users.insert(in);             /* before the schema exists */

    users.schema(
        {{"plan", FieldSpec(ValType::String).with_default("free")}});

    Doc q;
    q.set_str("name", "A");
    Doc p;
    p.set_str("name", "B");
    users.update(q, p);

    Doc q2;
    q2.set_str("name", "B");
    Doc *r = users.find_one(q2);
    ASSERT_NOT_NULL(r, "updated doc found");
    ASSERT(!r->has("plan"), "update never back-fills defaults");
}

static void test_schema_check_function(void)
{
    auto db = Database::memory();
    auto &users = db->collection("users");
    users.schema({{"age", FieldSpec(ValType::Int)
                              .check_fn([](const Value &v) {
                                  return age_check_cpp(v) != 0;
                              })}});

    Doc in;
    in.set_int("age", 30);
    users.insert(in);

    Doc bad;
    bad.set_int("age", 999);
    bool threw = false;
    try {
        users.insert(bad);
    } catch (const ConstraintError &) {
        threw = true;
    }
    ASSERT(threw, "failed check rejected");
}

static void test_schema_validation_on_update(void)
{
    auto db = Database::memory();
    auto &users = db->collection("users");
    users.schema({{"age", ValType::Int}});

    Doc in;
    in.set_int("age", 30);
    users.insert(in);

    Doc q;
    q.set_int("age", 30);
    Doc p;
    p.set_str("age", "nope");
    bool threw = false;
    try {
        users.update(q, p);
    } catch (const ConstraintError &) {
        threw = true;
    }
    ASSERT(threw, "invalid update rejected");
}

static void test_schema_failed_update_leaves_doc_intact(void)
{
    auto db = Database::memory();
    auto &users = db->collection("users");
    users.schema({{"age", ValType::Int}});

    Doc in;
    in.set_str("name", "A");
    in.set_int("age", 30);
    users.insert(in);

    Doc q;
    q.set_str("name", "A");
    Doc p;
    p.set_str("age", "bad");
    bool threw = false;
    try {
        users.update(q, p);
    } catch (const ConstraintError &) {
        threw = true;
    }
    ASSERT(threw, "invalid update rejected");

    Doc q2;
    q2.set_str("name", "A");
    Doc *r = users.find_one(q2);
    ASSERT_NOT_NULL(r, "doc still there");
    auto age = r->try_get_int("age");
    ASSERT(age.has_value() && *age == 30,
           "doc unchanged — no half-applied update");
}

static void test_schema_is_session_level(void)
{
    auto db = Database::memory();
    auto &users = db->collection("users");
    users.schema({{"age", FieldSpec(ValType::Int).require()}});

    auto fields = users.schema_fields();
    ASSERT_EQ(fields.size(), 1u, "one field");
    ASSERT(fields[0] == "age", "field name");

    /* same session, same object — schema still there */
    auto &again = db->collection("users");
    ASSERT(&again == &users, "same collection object");
    ASSERT_EQ(again.schema_fields().size(), 1u, "schema kept");
}

static void test_schema_bad_default_rejected(void)
{
    auto db = Database::memory();
    auto &users = db->collection("users");
    bool threw = false;
    try {
        users.schema(
            {{"age", FieldSpec(ValType::Int).with_default("not-int")}});
    } catch (const std::invalid_argument &) {
        threw = true;
    }
    ASSERT(threw, "bad default rejected (python QueryError)");
}

static void test_schema_fk_ok(void)
{
    auto db = Database::memory();
    Doc t;
    t.set_str("code", "t1");
    db->collection("teams").insert(t);

    auto &players = db->collection("players");
    players.foreign_key("team", "teams", "code");

    Doc p;
    p.set_str("name", "P");
    p.set_str("team", "t1");
    players.insert(p);
    ASSERT_EQ(players.count(), 1, "FK satisfied");
}

static void test_schema_fk_missing_ref(void)
{
    auto db = Database::memory();
    Doc t;
    t.set_str("code", "t1");
    db->collection("teams").insert(t);

    auto &players = db->collection("players");
    players.foreign_key("team", "teams", "code");

    Doc p;
    p.set_str("name", "P");
    p.set_str("team", "nope");
    bool threw = false;
    try {
        players.insert(p);
    } catch (const ConstraintError &) {
        threw = true;
    }
    ASSERT(threw, "dangling FK rejected");
}

static void test_schema_fk_none_allowed(void)
{
    auto db = Database::memory();
    auto &players = db->collection("players");
    players.foreign_key("team", "teams", "code");

    Doc p;
    p.set_str("name", "P");
    players.insert(p);           /* missing field -> no check */
    ASSERT_EQ(players.count(), 1, "absent FK field allowed");
}

static void test_schema_fk_default_refs_id(void)
{
    auto db = Database::memory();
    Doc t;
    t.set_str("code", "t1");
    Doc &team = db->collection("teams").insert(t);
    int team_id = team.id();

    auto &players = db->collection("players");
    players.foreign_key("team_id", "teams");   /* refs _id */

    Doc p;
    p.set_str("name", "P");
    p.set_int("team_id", team_id);
    players.insert(p);

    Doc bad;
    bad.set_str("name", "Q");
    bad.set_int("team_id", 9999);
    bool threw = false;
    try {
        players.insert(bad);
    } catch (const ConstraintError &) {
        threw = true;
    }
    ASSERT(threw, "unknown _id rejected");
}

static void test_schema_fk_validated_on_update(void)
{
    auto db = Database::memory();
    Doc t;
    t.set_str("code", "t1");
    db->collection("teams").insert(t);

    auto &players = db->collection("players");
    players.foreign_key("team", "teams", "code");

    Doc p;
    p.set_str("name", "P");
    p.set_str("team", "t1");
    Doc &ins = players.insert(p);

    Doc upd;
    upd.set_str("team", "ghost");
    bool threw = false;
    try {
        players.update_by_id(ins.id(), upd);
    } catch (const ConstraintError &) {
        threw = true;
    }
    ASSERT(threw, "FK validated on update");
}
