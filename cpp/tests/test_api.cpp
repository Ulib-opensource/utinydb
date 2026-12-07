/*
 * utest — API tests
 * ------------------------------------------------------------
 * Error policy / collection name validation, const API,
 * bool statuses, try_get_*, _id immutability, exists_id.
 */

#include "utest.h"
#include "utinydb.hpp"

#include <stdexcept>

/* ---- Collection name validation (item) ---- */

static void test_valid_collection_names(void)
{
    using namespace utinydb;

    ASSERT(valid_collection_name("users"), "simple name ok");
    ASSERT(valid_collection_name("_x9-Ab"), "charset ok");
    ASSERT(valid_collection_name("_"), "underscore ok");
    ASSERT(!valid_collection_name(""), "empty rejected");
    ASSERT(!valid_collection_name("_meta"), "_meta reserved");
    ASSERT(!valid_collection_name("9lives"), "must not start with digit");
    ASSERT(!valid_collection_name("a b"), "space rejected");
    ASSERT(!valid_collection_name("a\"b"), "quote rejected");
    ASSERT(!valid_collection_name("a.b"), "dot rejected");
    ASSERT(!valid_collection_name(std::string(65, 'x')), "too long rejected");

    auto db = Database::memory();
    bool threw = false;
    try {
        db->collection("bad name");
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    ASSERT(threw, "invalid name throws invalid_argument");
    threw = false;
    try {
        db->collection("_meta");
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    ASSERT(threw, "_meta throws invalid_argument");
    ASSERT_EQ(db->collection_count(), 0, "failed creates leave nothing behind");
}

/* ---- const API (item) ---- */

static void test_const_collection_api(void)
{
    using namespace utinydb;

    auto db = Database::memory();
    Doc d;
    d.set_str("name", "Alice");
    db->collection("users").insert(d);

    const Database& cdb = *db;
    const Collection& users = cdb.collection("users");
    ASSERT_EQ(users.count(), 1, "const collection() works");

    bool threw = false;
    try {
        cdb.collection("missing");
    } catch (const std::out_of_range&) {
        threw = true;
    }
    ASSERT(threw, "const collection() on missing throws out_of_range");

    ASSERT_NULL(cdb.find_collection("missing"), "find_collection missing");
    ASSERT_NOT_NULL(cdb.find_collection("users"), "find_collection found");

    /* const find returns const handles */
    const Doc *f = users.find_one(Doc());
    ASSERT_NOT_NULL(f, "const find_one");
    ASSERT_EQ(f->id(), 1, "const handle id");
    auto all = users.find_all();
    ASSERT_EQ((int)all.size(), 1, "const find_all");
    std::vector<const Doc*> by_id;
    const Doc *g = users.get(1);
    ASSERT_NOT_NULL(g, "const get");
    ASSERT(users.exists(Doc()), "const exists");
}

/* ---- bool statuses (item) ---- */

static void test_bool_status(void)
{
    using namespace utinydb;

    auto db = Database::memory();
    auto& users = db->collection("users");
    Doc d;
    d.set_str("name", "Alice");
    users.insert(d);

    ASSERT(users.update_by_id(1, Doc()), "update_by_id existing -> true");
    ASSERT(!users.update_by_id(99, Doc()), "update_by_id missing -> false");
    ASSERT(users.remove_by_id(1), "remove_by_id existing -> true");
    ASSERT(!users.remove_by_id(1), "remove_by_id missing -> false");
    ASSERT_EQ(users.count(), 0, "doc actually removed");
}

/* ---- try_get (item) ---- */

static void test_try_get(void)
{
    using namespace utinydb;

    Doc d;
    d.set_str("s", "hello");
    d.set_int("i", 42);
    d.set_dbl("x", 3.5);
    d.set_bool("b", true);
    d.set_null("n");

    ASSERT(d.try_get_str("s").value_or("") == "hello", "try_get_str hit");
    ASSERT(!d.try_get_str("i"), "try_get_str wrong type -> nullopt");
    ASSERT(!d.try_get_str("missing"), "try_get_str missing -> nullopt");
    ASSERT(d.try_get_int("i").value_or(-1) == 42, "try_get_int hit");
    ASSERT(!d.try_get_int("s"), "try_get_int wrong type -> nullopt");
    ASSERT(d.try_get_dbl("x").value_or(0.0) == 3.5, "try_get_dbl hit");
    ASSERT(!d.try_get_dbl("i"), "try_get_dbl wrong type -> nullopt");
    ASSERT(d.try_get_bool("b").value_or(false), "try_get_bool hit");
    ASSERT(!d.try_get_bool("i"), "try_get_bool wrong type -> nullopt");
    ASSERT(!d.try_get_int("missing"), "try_get_int missing -> nullopt");

    /* lifetime: a fresh view reflects later mutations */
    d.set_str("s", "world");
    ASSERT(d.try_get_str("s").value_or("") == "world", "try_get_str fresh view");
}

/* ---- _id immutability (item) ---- */

static void test_id_immutable(void)
{
    using namespace utinydb;

    /* A fresh doc (no real id yet): _id still behaves like a normal
     * field — only documents that carry an id are protected. */
    Doc fresh;
    fresh.set_int("_id", 7);
    fresh.remove_field("_id");
    ASSERT(!fresh.has("_id"), "fresh doc can drop its _id field");

    auto db = Database::memory();
    auto& users = db->collection("users");
    Doc user;
    user.set_str("name", "Alice");
    user.set_int("_id", 999);          /* user-supplied _id: ignored */
    Doc& stored = users.insert(user);
    ASSERT_EQ(stored.id(), 1, "insert assigns id 1");
    ASSERT_EQ(stored.get_int("_id"), 1, "user _id not applied on insert");

    /* update() never applies "_id" from data */
    Doc patch;
    patch.set_int("_id", 55);
    patch.set_str("name", "Bob");
    users.update_by_id(1, patch);
    ASSERT_EQ(users.get(1)->get_int("_id"), 1, "update skips _id");
    ASSERT_EQ(users.get(1)->id(), 1, "update keeps id");

    /* set_* and remove_field on a stored doc are ignored */
    Doc *stored_ptr = users.get(1);
    stored_ptr->set_int("_id", 42);
    stored_ptr->set_str("_id", "nope");
    ASSERT_EQ(stored_ptr->get_int("_id"), 1, "set_*(_id) ignored on stored doc");
    stored_ptr->remove_field("_id");
    ASSERT(stored_ptr->has("_id"), "remove_field(_id) ignored on stored doc");
}

/* Note on remove_field: on a doc created WITHOUT touching _id first,
 * the field can still be removed (id_ == -1). The guard only protects
 * documents that carry a real id. */

/* ---- exists_id (item) ---- */

static void test_exists_id(void)
{
    using namespace utinydb;

    auto db = Database::memory();
    auto& users = db->collection("users");
    Doc d;
    d.set_str("name", "Alice");
    users.insert(d);

    ASSERT(users.exists_id(1), "existing id");
    ASSERT(!users.exists_id(42), "missing id");
    ASSERT(!users.exists_id(-1), "negative id");
}
