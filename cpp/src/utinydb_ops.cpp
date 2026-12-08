/*
 * utinydb_ops.cpp — atomic update operations (ops).
 *
 * Feature parity with the Python reference (python/utinydb/operations.py
 * + Collection._apply_update): build the change on a clone, then commit
 * in place; "_id" is immutable and checked BEFORE anything is applied.
 *
 * Field names are top-level only for now (dot paths land with the
 * paths feature, like the C build).
 */

#include "utinydb.hpp"

#include <algorithm>
#include <ctime>
#include <iomanip>
#include <sstream>

namespace utinydb {

/* ------------------------------------------------------------ */
/* Op factories                                                 */
/* ------------------------------------------------------------ */

Op Op::increment(const std::string &field, double amount)
{
    Op op;
    op.type = Type::Increment;
    op.field = field;
    op.amount = amount;
    return op;
}

Op Op::decrement(const std::string &field, double amount)
{
    Op op;
    op.type = Type::Decrement;
    op.field = field;
    op.amount = amount;
    return op;
}

Op Op::set(const std::string &field, Value value)
{
    Op op;
    op.type = Type::Set;
    op.field = field;
    op.value = std::move(value);
    return op;
}

Op Op::unset(const std::string &field)
{
    Op op;
    op.type = Type::Unset;
    op.field = field;
    return op;
}

Op Op::push(const std::string &field, Value value)
{
    Op op;
    op.type = Type::Push;
    op.field = field;
    op.value = std::move(value);
    return op;
}

Op Op::pull(const std::string &field, Value value)
{
    Op op;
    op.type = Type::Pull;
    op.field = field;
    op.value = std::move(value);
    return op;
}

Op Op::addToSet(const std::string &field, Value value)
{
    Op op;
    op.type = Type::AddToSet;
    op.field = field;
    op.value = std::move(value);
    return op;
}

Op Op::min(const std::string &field, Value value)
{
    Op op;
    op.type = Type::Min;
    op.field = field;
    op.value = std::move(value);
    return op;
}

Op Op::max(const std::string &field, Value value)
{
    Op op;
    op.type = Type::Max;
    op.field = field;
    op.value = std::move(value);
    return op;
}

Op Op::toggle(const std::string &field)
{
    Op op;
    op.type = Type::Toggle;
    op.field = field;
    return op;
}

Op Op::currentTimestamp(const std::string &field)
{
    Op op;
    op.type = Type::CurrentTimestamp;
    op.field = field;
    return op;
}

Op Op::removeField(const std::string &field)
{
    Op op;
    op.type = Type::RemoveField;
    op.field = field;
    return op;
}

Op Op::renameField(const std::string &oldName, const std::string &newName)
{
    Op op;
    op.type = Type::RenameField;
    op.field = oldName;
    op.field2 = newName;
    return op;
}

/* ------------------------------------------------------------ */
/* Apply                                                        */
/* ------------------------------------------------------------ */

namespace {

const Value *doc_get(const Doc &doc, const std::string &key)
{
    for (const auto &kv : doc.fields())
        if (kv.first == key) return &kv.second;
    return nullptr;
}

/* Store a value through the public setters (type switch). */
void doc_put(Doc &doc, const std::string &key, const Value &v)
{
    if (const auto *b = std::get_if<bool>(&v)) {
        doc.set_bool(key, *b);
    } else if (const auto *i = std::get_if<int64_t>(&v)) {
        doc.set_int(key, *i);
    } else if (const auto *d = std::get_if<double>(&v)) {
        doc.set_dbl(key, *d);
    } else if (const auto *s = std::get_if<std::string>(&v)) {
        doc.set_str(key, *s);
    } else if (const auto *o = std::get_if<std::shared_ptr<Doc>>(&v)) {
        if (*o) doc.set_object(key, **o);
        else doc.set_null(key);
    } else if (const auto *a =
                   std::get_if<std::shared_ptr<ValueArray>>(&v)) {
        if (*a) doc.set_array(key, (*a)->items);
        else doc.set_null(key);
    } else {
        doc.set_null(key);
    }
}

bool val_as_num(const Value &v, double &out)
{
    if (const auto *i = std::get_if<int64_t>(&v)) {
        out = static_cast<double>(*i);
        return true;
    }
    if (const auto *d = std::get_if<double>(&v)) {
        out = *d;
        return true;
    }
    return false;
}

bool val_truthy(const Value &v)
{
    if (const auto *b = std::get_if<bool>(&v)) return *b;
    if (const auto *i = std::get_if<int64_t>(&v)) return *i != 0;
    if (const auto *d = std::get_if<double>(&v)) return *d != 0;
    if (const auto *s = std::get_if<std::string>(&v)) return !s->empty();
    if (std::holds_alternative<std::nullptr_t>(v)) return false;
    return true;                     /* objects / arrays */
}

void apply_numeric(Doc &doc, const Op &op, bool subtract)
{
    const Value *cur = doc_get(doc, op.field);
    double num = 0;
    bool is_int = true;
    int64_t inum = 0;
    if (cur) {
        if (const auto *i = std::get_if<int64_t>(cur)) {
            inum = *i;
            num = static_cast<double>(*i);
        } else if (const auto *d = std::get_if<double>(cur)) {
            is_int = false;
            num = *d;
        }
        /* other types behave like 0 (python raises; we heal) */
    }
    if (is_int && op.amount == static_cast<double>(
                        static_cast<int64_t>(op.amount))) {
        int64_t delta = static_cast<int64_t>(op.amount);
        doc.set_int(op.field, inum + (subtract ? -delta : delta));
    } else {
        double amount = subtract ? -op.amount : op.amount;
        doc.set_dbl(op.field, (is_int ? static_cast<double>(inum) : num) +
                                  amount);
    }
}

void apply_minmax(Doc &doc, const Op &op, bool is_max)
{
    const Value *cur = doc_get(doc, op.field);
    if (!cur || std::holds_alternative<std::nullptr_t>(*cur)) {
        doc_put(doc, op.field, op.value);
        return;
    }
    bool replace = false;
    double a, b;
    if (val_as_num(op.value, a) && val_as_num(*cur, b)) {
        replace = is_max ? (a > b) : (a < b);
    } else if (const auto *sa = std::get_if<std::string>(&op.value)) {
        if (const auto *sb = std::get_if<std::string>(cur)) {
            int cmp = sa->compare(*sb);
            replace = is_max ? (cmp > 0) : (cmp < 0);
        } else {
            return;                 /* mixed types: python TypeError */
        }
    } else {
        return;
    }
    if (replace) doc_put(doc, op.field, op.value);
}

void apply_toggle(Doc &doc, const Op &op)
{
    const Value *cur = doc_get(doc, op.field);
    bool truthy = cur ? val_truthy(*cur) : false;
    doc.set_bool(op.field, !truthy);
}

void apply_push(Doc &doc, const Op &op, bool only_if_absent)
{
    const Value *cur = doc_get(doc, op.field);
    std::shared_ptr<ValueArray> arr;
    bool created = false;
    if (cur) {
        if (const auto *p = std::get_if<std::shared_ptr<ValueArray>>(cur))
            arr = *p;
        else if (std::holds_alternative<std::nullptr_t>(*cur))
            arr.reset();
        else
            return;                 /* not a list -> no-op (python) */
    }
    if (!arr) {
        arr = std::make_shared<ValueArray>();
        created = true;
    }
    if (only_if_absent) {
        for (const auto &e : arr->items)
            if (value_eq(e, op.value)) return;
    }
    arr->items.push_back(op.value);
    if (created) doc.set_array(op.field, arr->items);
}

void apply_pull(Doc &doc, const Op &op)
{
    const Value *cur = doc_get(doc, op.field);
    if (!cur) return;
    const auto *p = std::get_if<std::shared_ptr<ValueArray>>(cur);
    if (!p || !*p) return;
    auto &items = (*p)->items;
    items.erase(std::remove_if(items.begin(), items.end(),
                               [&](const Value &e) {
                                   return value_eq(e, op.value);
                               }),
                items.end());
}

void apply_one(Doc &doc, const Op &op)
{
    switch (op.type) {
    case Op::Type::Increment:
        apply_numeric(doc, op, false);
        break;
    case Op::Type::Decrement:
        apply_numeric(doc, op, true);
        break;
    case Op::Type::Set:
        doc_put(doc, op.field, op.value);
        break;
    case Op::Type::Unset:
    case Op::Type::RemoveField:
        doc.remove_field(op.field);
        break;
    case Op::Type::Push:
        apply_push(doc, op, false);
        break;
    case Op::Type::AddToSet:
        apply_push(doc, op, true);
        break;
    case Op::Type::Pull:
        apply_pull(doc, op);
        break;
    case Op::Type::Min:
        apply_minmax(doc, op, false);
        break;
    case Op::Type::Max:
        apply_minmax(doc, op, true);
        break;
    case Op::Type::Toggle:
        apply_toggle(doc, op);
        break;
    case Op::Type::CurrentTimestamp: {
        std::time_t now = std::time(nullptr);
        std::tm tmv{};
#if defined(_WIN32)
        localtime_s(&tmv, &now);
#else
        localtime_r(&now, &tmv);
#endif
        std::ostringstream oss;
        oss << std::put_time(&tmv, "%Y-%m-%dT%H:%M:%S");
        doc.set_str(op.field, oss.str());
        break;
    }
    case Op::Type::RenameField: {
        const Value *v = doc_get(doc, op.field);
        if (!v) break;              /* missing old name: no-op */
        Value copy = *v;
        doc.remove_field(op.field);
        doc_put(doc, op.field2, copy);   /* overwrites like python */
        break;
    }
    }
}

void validate(const std::vector<Op> &ops)
{
    for (const auto &op : ops)
        if (op.field == "_id")
            throw ConstraintError(
                    "_id is immutable and cannot be updated");
}

} /* anonymous namespace */

/* ------------------------------------------------------------ */
/* Public API                                                   */
/* ------------------------------------------------------------ */

int Collection::update_ops(const Doc &query, const std::vector<Op> &ops)
{
    validate(ops);
    int updated = 0;
    for (auto &dp : docs_) {
        if (!matches(*dp, query)) continue;
        /* python _apply_update on the ops path: before_update
         * receives the op list, then apply, then after_update */
        run_before_ops(ops);
        Doc cand = dp->clone();
        for (const auto &op : ops) apply_one(cand, op);
        /* validate the candidate BEFORE committing (python) */
        if (!schema_rules_.empty() || !fks_.empty())
            validate_schema_(cand, false);
        *dp = std::move(cand);
        updated++;
        if (db_) db_->invalidate_cache(name_);
        run_after("after_update", *dp);
    }
    if (updated > 0) {
        indexes_rebuild_();      /* throws — docs stay committed */
        auto_save();
    }
    return updated;
}

bool Collection::update_by_id_ops(int id, const std::vector<Op> &ops)
{
    validate(ops);
    Doc *target = get(id);
    if (!target) return false;
    run_before_ops(ops);
    Doc cand = target->clone();
    for (const auto &op : ops) apply_one(cand, op);
    if (!schema_rules_.empty() || !fks_.empty())
        validate_schema_(cand, false);
    *target = std::move(cand);
    if (db_) db_->invalidate_cache(name_);
    run_after("after_update", *target);
    indexes_rebuild_();          /* throws — doc stays committed */
    auto_save();
    return true;
}

} /* namespace utinydb */
