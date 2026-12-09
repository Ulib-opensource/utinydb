/*
 * test_nested.cpp — nested values (objects & arrays): storage, JSON
 * round-trip, dot-path queries, copy semantics, CSV cells.
 */

static bool same_fields(const Doc &a, const Doc &b)
{
    if (a.field_count() != b.field_count()) return false;
    for (const auto &[k, v] : a.fields()) {
        const Value *bv = nullptr;
        for (const auto &[k2, v2] : b.fields())
            if (k2 == k) {
                bv = &v2;
                break;
            }
        if (!bv || !value_eq(v, *bv)) return false;
    }
    return true;
}

static void test_nested_parse(void)
{
    auto db = Database::memory();
    std::string json =
            "{\"c\":[{\"name\":\"Ada\","
            "\"address\":{\"city\":\"Nice\",\"zip\":6000},"
            "\"tags\":[\"a\",\"b\"]}]}";
    ASSERT(detail_json_parse(*db, json), "parse nested");
    const Doc &doc = db->collection("c").doc_at(0);
    ASSERT(doc.get_type("address") == ValType::Object, "object type");
    ASSERT(doc.get_type("tags") == ValType::Array, "array type");

    auto addr = doc.get_object("address");
    ASSERT(addr != nullptr, "object handle");
    ASSERT(std::string(addr->get_str("city")) == "Nice", "nested read");
    ASSERT_EQ((int)addr->get_int("zip"), 6000, "nested int preserved");

    auto tags = doc.get_array("tags");
    ASSERT(tags != nullptr, "array handle");
    ASSERT_EQ((int)tags->items.size(), 2, "list preserved");
    ASSERT(std::get<std::string>(tags->items[0]) == "a", "item 0");
}

static void test_nested_roundtrip(void)
{
    auto db = Database::memory();
    std::string json =
            "{\"c\":[{\"_id\":1,"
            "\"deep\":{\"a\":{\"b\":[1,2,{\"c\":true}]},"
            "\"xs\":[[1],2]}}]}";
    ASSERT(detail_json_parse(*db, json), "parse deep");
    const Doc &doc = db->collection("c").doc_at(0);

    std::string compact = detail_json_write(*db, false);
    auto db2 = Database::memory();
    ASSERT(detail_json_parse(*db2, compact), "reparse compact");
    ASSERT(same_fields(db2->collection("c").doc_at(0), doc),
           "compact round-trip");

    std::string pretty = detail_json_write(*db, true);
    auto db3 = Database::memory();
    ASSERT(detail_json_parse(*db3, pretty), "reparse pretty");
    ASSERT(same_fields(db3->collection("c").doc_at(0), doc),
           "pretty round-trip");
}

static void test_nested_query(void)
{
    auto db = Database::memory();
    auto &c = db->collection("t");
    Doc d;
    d.set_str("name", "Ada");
    Doc addr;
    addr.set_str("city", "Nice");
    addr.set_int("zip", 6000);
    d.set_object("address", addr);
    std::vector<Value> tags;
    tags.push_back(std::string("x"));
    tags.push_back(std::string("y"));
    d.set_array("tags", tags);
    c.insert(d);

    Doc q;
    q.set_str("address.city", "Nice");
    ASSERT_EQ((int)c.find(q).size(), 1, "dot-path matches");

    Doc q2;
    q2.set_str("address.city", "Paris");
    ASSERT_EQ((int)c.find(q2).size(), 0, "dot-path mismatch");

    Doc q3;
    q3.set_int("address.zip", 6000);
    ASSERT_EQ((int)c.find(q3).size(), 1, "nested int match");

    /* python _resolve: list indices NOT reachable from queries */
    Doc q4;
    q4.set_str("tags.0", "x");
    ASSERT_EQ((int)c.find(q4).size(), 0, "list index not resolved");

    Doc q5;
    std::vector<Value> want;
    want.push_back(std::string("x"));
    want.push_back(std::string("y"));
    q5.set_array("tags", want);
    ASSERT_EQ((int)c.find(q5).size(), 1, "whole-array equality");
}

static void test_nested_copy(void)
{
    auto db = Database::memory();
    auto &c = db->collection("t");
    Doc d;
    Doc obj;
    obj.set_int("n", 1);
    d.set_object("obj", obj);
    c.insert(d);

    auto list = c.to_list();
    Doc mutated;
    mutated.set_int("n", 99);
    list[0].set_object("obj", mutated);

    auto orig = c.doc_at(0).get_object("obj");
    ASSERT_EQ((int)orig->get_int("n"), 1, "insert stored a deep copy");

    Doc doc;
    Doc five;
    five.set_int("n", 5);
    doc.set_object("obj", five);
    Doc copy = doc.clone();
    Doc seven;
    seven.set_int("n", 7);
    copy.set_object("obj", seven);
    ASSERT_EQ((int)doc.get_object("obj")->get_int("n"), 5,
              "clone deep (nested)");
}

static void test_nested_csv(void)
{
    auto db = Database::memory();
    auto &c = db->collection("t");
    Doc d;
    d.set_str("name", "Ada");
    Doc addr;
    addr.set_str("city", "Nice");
    d.set_object("address", addr);
    c.insert(d);

    std::string text = c.to_csv();
    ASSERT(text.find("\"{\"\"city\"\":\"\"Nice\"\"}\"") != std::string::npos,
           "CSV cell is JSON (RFC-quoted)");

    Doc d2;
    d2.set_str("name", "Bob");
    Doc obj;
    obj.set_str("s", "a,b");
    d2.set_object("obj", obj);
    c.insert(d2);
    std::string text2 = c.to_csv();
    ASSERT(text2.find("\"{\"\"s\"\":\"\"a,b\"\"}\"") != std::string::npos,
           "nested CSV quoted");
}
