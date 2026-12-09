/*
 * test_hooks.cpp — before/after middleware hooks
 * (python collection.before|after / HookManager parity).
 *
 * C++ aborts a hook by throwing (python raises) — the exception
 * propagates out of the operation exactly like the python one.
 */

#include <stdexcept>

#include <cstdio>
#include <cstring>

struct HookCount {
    int  fired = 0;
    char last[64] = {0};
};

static void test_hooks_before_insert(void)
{
    auto db = Database::memory();
    auto& users = db->collection("users");
    HookCount ctx;
    users.before("insert", [&ctx](Doc& d) -> std::optional<Doc> {
        ctx.fired++;
        d.set_str("status", "active");
        return std::nullopt;
    });

    Doc in;
    in.set_str("name", "Alice");
    Doc& out = users.insert(in);
    ASSERT_EQ(ctx.fired, 1, "hook fired");
    ASSERT(std::string(out.get_str("status")) == "active",
           "hook transformed the doc");
    ASSERT_EQ(users.count(), 1, "doc stored");
}

static void test_hooks_after_insert(void)
{
    auto db = Database::memory();
    auto& users = db->collection("users");
    HookCount ctx;
    users.after("insert", [&ctx](Doc& d) {
        ctx.fired++;
        std::snprintf(ctx.last, sizeof ctx.last, "%s",
                      d.get_str("name"));
    });

    Doc in;
    in.set_str("name", "Alice");
    users.insert(in);
    ASSERT_EQ(ctx.fired, 1, "after hook fired");
    ASSERT(std::string(ctx.last) == "Alice", "saw the stored doc");
}

static void test_hooks_before_update(void)
{
    auto db = Database::memory();
    auto& users = db->collection("users");
    Doc seed;
    seed.set_str("name", "Alice");
    users.insert(seed);

    HookCount before;
    HookCount after;
    users.before("update",
        [&before](Doc& payload) -> std::optional<Doc> {
            before.fired++;
            payload.set_str("touched", "yes");
            return std::nullopt;
        });
    users.after("update", [&after](Doc& d) {
        after.fired++;
        std::snprintf(after.last, sizeof after.last, "%lld",
                      (long long)d.get_int("age"));
    });

    Doc patch;
    patch.set_int("age", 25);
    ASSERT_EQ(users.update(Doc{}, patch), 1, "one doc updated");
    ASSERT_EQ(before.fired, 1, "before_update fired");
    ASSERT_EQ(after.fired, 1, "after_update fired");
    Doc* got = users.get(1);
    ASSERT_EQ((int)got->get_int("age"), 25, "patch applied");
    ASSERT(std::string(got->get_str("touched")) == "yes",
           "before_update transformed the payload");
    ASSERT(std::string(after.last) == "25",
           "after_update saw commit");
}

static void test_hooks_reject_insert(void)
{
    auto db = Database::memory();
    auto& users = db->collection("users");
    HookCount ctx;
    users.before("insert", [&ctx](Doc&) -> std::optional<Doc> {
        ctx.fired++;
        throw std::runtime_error("name is required");
    });

    Doc in;
    in.set_int("age", 25);
    bool threw = false;
    try {
        users.insert(in);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    ASSERT(threw, "insert rejected (hook threw)");
    ASSERT_EQ(ctx.fired, 1, "hook fired");
    ASSERT_EQ(users.count(), 0, "nothing stored");
}

static void test_hooks_reject_update(void)
{
    auto db = Database::memory();
    auto& users = db->collection("users");
    Doc seed;
    seed.set_int("age", 1);
    users.insert(seed);

    HookCount ctx;
    users.before("update", [&ctx](Doc&) -> std::optional<Doc> {
        ctx.fired++;
        throw std::runtime_error("blocked");
    });

    Doc patch;
    patch.set_int("age", 99);
    bool threw = false;
    try {
        users.update(Doc{}, patch);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    ASSERT(threw, "update aborted");
    ASSERT_EQ((int)users.get(1)->get_int("age"), 1,
              "doc unchanged (no half update)");
}

static void test_hooks_replace_payload(void)
{
    auto db = Database::memory();
    auto& col = db->collection("t");
    HookCount ctx;
    col.before("insert", [&ctx](Doc&) -> std::optional<Doc> {
        ctx.fired++;
        Doc fresh;
        fresh.set_str("name", "replaced");
        return fresh;
    });

    Doc in;
    in.set_str("name", "original");
    Doc& out = col.insert(in);
    ASSERT_EQ(ctx.fired, 1, "hook fired");
    ASSERT(std::string(out.get_str("name")) == "replaced",
           "replacement used");
    ASSERT_EQ(col.count(), 1, "one doc");
}

static void test_hooks_delete(void)
{
    auto db = Database::memory();
    auto& users = db->collection("users");
    Doc a;
    a.set_str("name", "Alice");
    users.insert(a);
    Doc b;
    b.set_str("name", "Bob");
    users.insert(b);

    HookCount before;
    HookCount after;
    users.before("delete", [&before](Doc& d) -> std::optional<Doc> {
        before.fired++;
        std::snprintf(before.last, sizeof before.last, "%d",
                      (int)d.id());
        return std::nullopt;   /* return discarded by design */
    });
    users.after("delete", [&after](Doc& d) {
        after.fired++;
        std::snprintf(after.last, sizeof after.last, "%s",
                      d.get_str("name"));
    });

    ASSERT_EQ(users.remove(Doc{}), 2, "both deleted");
    ASSERT_EQ(before.fired, 2, "before_delete fired per doc");
    ASSERT_EQ(after.fired, 2, "after_delete fired per doc");
    ASSERT(std::string(after.last) == "Bob",
           "after_delete saw the removed doc's data");
    ASSERT_EQ(users.count(), 0, "collection empty");
}

static void test_hooks_ops(void)
{
    auto db = Database::memory();
    auto& col = db->collection("t");
    Doc seed;
    seed.set_int("n", 1);
    col.insert(seed);

    HookCount ctx;
    col.before_update_ops([&ctx](const std::vector<Op>& ops) {
        ctx.fired++;
        std::snprintf(ctx.last, sizeof ctx.last, "%zu",
                      ops.size());
    });

    std::vector<Op> ops = {Op::increment("n", 4)};
    ASSERT_EQ(col.update_ops(Doc{}, ops), 1, "ops update applied");
    ASSERT_EQ(ctx.fired, 1, "ops hook fired");
    ASSERT(std::string(ctx.last) == "1", "saw the op list");
    ASSERT_EQ((int)col.get(1)->get_int("n"), 5,
              "value incremented");

    /* abort path: a throwing ops hook stops the update */
    col.before_update_ops(
        [](const std::vector<Op>&) { throw std::runtime_error("x"); });
    ops = {Op::increment("n", 10)};
    bool threw = false;
    try {
        col.update_ops(Doc{}, ops);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    ASSERT(threw, "ops update aborted");
    ASSERT_EQ((int)col.get(1)->get_int("n"), 5, "value unchanged");
}

static void test_hooks_order(void)
{
    auto db = Database::memory();
    auto& col = db->collection("t");
    int seq = 0, first_at = 0, second_at = 0;
    col.before("insert", [&](Doc&) -> std::optional<Doc> {
        if (first_at == 0) first_at = ++seq;
        return std::nullopt;
    });
    col.before("insert", [&](Doc&) -> std::optional<Doc> {
        if (second_at == 0) second_at = ++seq;
        return std::nullopt;
    });

    Doc d;
    d.set_str("v", "x");
    col.insert(d);
    ASSERT_EQ(first_at, 1, "first hook ran first");
    ASSERT_EQ(second_at, 2, "second hook ran second");
}

static void test_hooks_by_id_paths(void)
{
    auto db = Database::memory();
    auto& col = db->collection("t");
    Doc seed;
    seed.set_int("n", 1);
    Doc& stored = col.insert(seed);
    int id = (int)stored.id();

    HookCount ctx;
    col.before("update", [&ctx](Doc& payload) -> std::optional<Doc> {
        ctx.fired++;
        payload.set_str("touched", "yes");
        return std::nullopt;
    });
    col.before("delete", [&ctx](Doc&) -> std::optional<Doc> {
        ctx.fired++;
        return std::nullopt;
    });

    Doc patch;
    patch.set_int("n", 2);
    ASSERT(col.update_by_id(id, patch), "update_by_id ran");
    ASSERT(std::string(col.get(id)->get_str("touched")) == "yes",
           "update_by_id fired before_update");

    ASSERT(col.remove_by_id(id), "delete_by_id ran");
    ASSERT_EQ(ctx.fired, 2, "delete_by_id fired before_delete");
    ASSERT_EQ(col.count(), 0, "doc gone");
}
