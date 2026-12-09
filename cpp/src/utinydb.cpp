/*
 * utinydb.cpp — Core implementation: Doc, Collection, Database
 */

#include "utinydb.hpp"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <tuple>

#ifndef _WIN32
  #include <unistd.h>
  #include <fcntl.h>
  #include <sys/file.h>
  #include <sys/stat.h>
#else
  #include <io.h>
#endif

namespace utinydb {

/* ============================================================
 * Collection name validation (item: validation des noms)
 * ============================================================ */

bool valid_collection_name(const std::string& name) noexcept
{
    if (name.empty() || name.size() > 64) return false;
    if (name == "_meta") return false;
    auto alnum = [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9');
    };
    char c0 = name[0];
    bool first_ok = (c0 >= 'a' && c0 <= 'z') || (c0 >= 'A' && c0 <= 'Z') ||
                    c0 == '_';
    if (!first_ok) return false;   /* no leading digit */
    for (size_t i = 1; i < name.size(); i++) {
        char c = name[i];
        if (!(alnum(c) || c == '_' || c == '-')) return false;
    }
    return true;
}

/* ============================================================
 * Doc — Document
 * ============================================================ */

Value *Doc::find_val(const std::string& key)
{
    for (auto& [k, v] : fields_)
        if (k == key) return &v;
    return nullptr;
}

const Value *Doc::find_val(const std::string& key) const
{
    for (const auto& [k, v] : fields_)
        if (k == key) return &v;
    return nullptr;
}

void Doc::set_value(const std::string& key, Value val)
{
    if (auto *v = find_val(key)) {
        *v = std::move(val);
    } else {
        fields_.emplace_back(key, std::move(val));
    }
}

/* _id protection (item): once a document has a real id, writes to the
 * "_id" field are ignored — the id is immutable. */

void Doc::set_object(const std::string &key, Doc value)
{
    set_value(key, std::make_shared<Doc>(std::move(value)));
}

void Doc::set_array(const std::string &key, std::vector<Value> values)
{
    set_value(key, std::make_shared<ValueArray>(ValueArray{
                           std::move(values)}));
}

std::shared_ptr<Doc> Doc::get_object(const std::string &key) const
{
    const Value *v = find_val(key);
    if (!v) return nullptr;
    if (const auto *p = std::get_if<std::shared_ptr<Doc>>(v)) return *p;
    return nullptr;
}

std::shared_ptr<ValueArray> Doc::get_array(
        const std::string &key) const
{
    const Value *v = find_val(key);
    if (!v) return nullptr;
    if (const auto *p = std::get_if<std::shared_ptr<ValueArray>>(v))
        return *p;
    return nullptr;
}

/* Deep value equality — python == semantics. */
bool value_eq(const Value &a, const Value &b)
{
    auto as_num = [](const Value &v, double &out) -> bool {
        if (const auto *i = std::get_if<int64_t>(&v)) {
            out = static_cast<double>(*i);
            return true;
        }
        if (const auto *d = std::get_if<double>(&v)) {
            out = *d;
            return true;
        }
        return false;
    };
    double da, db;
    if (as_num(a, da) && as_num(b, db)) return da == db;

    if (const auto *oa = std::get_if<std::shared_ptr<Doc>>(&a)) {
        const auto *ob = std::get_if<std::shared_ptr<Doc>>(&b);
        if (!ob) return false;
        if (!*oa || !*ob) return *oa == *ob;
        if ((*oa)->field_count() != (*ob)->field_count()) return false;
        for (const auto &[k, v] : (*oa)->fields()) {
            const Value *bv = nullptr;
            for (const auto &[bk, bv2] : (*ob)->fields())
                if (bk == k) { bv = &bv2; break; }
            if (!bv || !value_eq(v, *bv)) return false;
        }
        return true;
    }
    if (const auto *aa = std::get_if<std::shared_ptr<ValueArray>>(&a)) {
        const auto *ab = std::get_if<std::shared_ptr<ValueArray>>(&b);
        if (!ab) return false;
        if (!*aa || !*ab) return *aa == *ab;
        if ((*aa)->items.size() != (*ab)->items.size()) return false;
        for (size_t i = 0; i < (*aa)->items.size(); i++)
            if (!value_eq((*aa)->items[i], (*ab)->items[i]))
                return false;
        return true;
    }
    return a == b;                  /* scalars (same alternative) */
}

void Doc::set_str(const std::string& key, const std::string& val)
{
    if (key == "_id" && id_ >= 0) return;
    set_value(key, val);
}

void Doc::set_int(const std::string& key, int64_t val)
{
    if (key == "_id" && id_ >= 0) return;
    set_value(key, val);
}

void Doc::set_dbl(const std::string& key, double val)
{
    if (key == "_id" && id_ >= 0) return;
    set_value(key, val);
}

void Doc::set_bool(const std::string& key, bool val)
{
    if (key == "_id" && id_ >= 0) return;
    set_value(key, val);
}

void Doc::set_null(const std::string& key)
{
    if (key == "_id" && id_ >= 0) return;
    set_value(key, nullptr);
}

/* Getters */

const char *Doc::get_str(const std::string& key) const
{
    const auto *v = find_val(key);
    if (v && std::holds_alternative<std::string>(*v))
        return std::get<std::string>(*v).c_str();
    return nullptr;
}

int64_t Doc::get_int(const std::string& key) const
{
    const auto *v = find_val(key);
    if (!v) return 0;
    if (std::holds_alternative<int64_t>(*v))
        return std::get<int64_t>(*v);
    if (std::holds_alternative<double>(*v))
        return static_cast<int64_t>(std::get<double>(*v));
    if (std::holds_alternative<bool>(*v))
        return std::get<bool>(*v) ? 1 : 0;
    return 0;
}

double Doc::get_dbl(const std::string& key) const
{
    const auto *v = find_val(key);
    if (!v) return 0.0;
    if (std::holds_alternative<double>(*v))
        return std::get<double>(*v);
    if (std::holds_alternative<int64_t>(*v))
        return static_cast<double>(std::get<int64_t>(*v));
    return 0.0;
}

bool Doc::get_bool(const std::string& key) const
{
    const auto *v = find_val(key);
    if (v && std::holds_alternative<bool>(*v))
        return std::get<bool>(*v);
    return false;
}

ValType Doc::get_type(const std::string& key) const
{
    const auto *v = find_val(key);
    if (!v) return ValType::Null;
    if (std::holds_alternative<std::nullptr_t>(*v)) return ValType::Null;
    if (std::holds_alternative<bool>(*v))           return ValType::Bool;
    if (std::holds_alternative<int64_t>(*v))        return ValType::Int;
    if (std::holds_alternative<double>(*v))         return ValType::Double;
    if (std::holds_alternative<std::string>(*v))    return ValType::String;
    if (std::holds_alternative<std::shared_ptr<Doc>>(*v))
        return ValType::Object;
    if (std::holds_alternative<std::shared_ptr<ValueArray>>(*v))
        return ValType::Array;
    return ValType::Null;
}

/* Strict getters (items: try_get / optional) */

std::optional<std::string_view> Doc::try_get_str(const std::string& key) const
{
    const auto *v = find_val(key);
    if (v && std::holds_alternative<std::string>(*v))
        return std::string_view(std::get<std::string>(*v));
    return std::nullopt;
}

std::optional<int64_t> Doc::try_get_int(const std::string& key) const
{
    const auto *v = find_val(key);
    if (v && std::holds_alternative<int64_t>(*v))
        return std::get<int64_t>(*v);
    return std::nullopt;
}

std::optional<double> Doc::try_get_dbl(const std::string& key) const
{
    const auto *v = find_val(key);
    if (v && std::holds_alternative<double>(*v))
        return std::get<double>(*v);
    return std::nullopt;
}

std::optional<bool> Doc::try_get_bool(const std::string& key) const
{
    const auto *v = find_val(key);
    if (v && std::holds_alternative<bool>(*v))
        return std::get<bool>(*v);
    return std::nullopt;
}

/* Utilities */

bool Doc::has(const std::string& key) const
{
    return find_val(key) != nullptr;
}

void Doc::remove_field(const std::string& key)
{
    if (key == "_id" && id_ >= 0) return;   /* _id is immutable */
    fields_.erase(
        std::remove_if(fields_.begin(), fields_.end(),
            [&key](const auto& p) { return p.first == key; }),
        fields_.end());
}

namespace {

/* Deep copy of a value: nested payloads are rebuilt, scalars copied. */
Value deep_clone_value(const Value &v)
{
    if (const auto *obj = std::get_if<std::shared_ptr<Doc>>(&v)) {
        if (*obj) return std::make_shared<Doc>((*obj)->clone());
        return std::shared_ptr<Doc>{};
    }
    if (const auto *arr = std::get_if<std::shared_ptr<ValueArray>>(&v)) {
        if (!arr || !*arr) return std::shared_ptr<ValueArray>{};
        ValueArray copy;
        copy.items.reserve((*arr)->items.size());
        for (const auto &e : (*arr)->items)
            copy.items.push_back(deep_clone_value(e));
        return std::make_shared<ValueArray>(std::move(copy));
    }
    return v;
}

} /* anonymous namespace */

Doc Doc::clone() const
{
    Doc out;
    out.fields_.reserve(fields_.size());
    for (const auto &[k, v] : fields_)
        out.fields_.emplace_back(k, deep_clone_value(v));
    out.id_ = id_;
    return out;
}

/* ============================================================
 * Query cache (python QueryCache parity)
 * ============================================================ */

QueryCache::QueryCache(int max_size) : max_size_(max_size)
{
    if (max_size < 1)
        throw std::invalid_argument("cache_size must be >= 1");
}

void QueryCache::invalidate(const std::string& collection)
{
    if (collection.empty()) {
        entries_.clear();
        return;
    }
    std::string prefix = collection + '\x1f';
    entries_.erase(
        std::remove_if(entries_.begin(), entries_.end(),
            [&](const Entry& e) {
                return e.key.rfind(prefix, 0) == 0;
            }),
        entries_.end());
}

void QueryCache::clear()
{
    entries_.clear();
}

bool QueryCache::get(const std::string& coll, const std::string& key,
                     std::vector<Doc*>& out)
{
    if (!enabled) return false;
    std::string full = coll + '\x1f' + key;
    for (size_t i = 0; i < entries_.size(); i++) {
        if (entries_[i].key == full) {
            /* move to LRU end */
            Entry e = std::move(entries_[i]);
            entries_.erase(entries_.begin() + (long)i);
            entries_.push_back(std::move(e));
            hits_++;
            for (Doc *d : entries_.back().refs)
                out.push_back(d);
            return true;
        }
    }
    misses_++;
    return false;
}

void QueryCache::put(const std::string& coll, const std::string& key,
                     const std::vector<Doc*>& refs)
{
    if (!enabled) return;
    std::string full = coll + '\x1f' + key;
    for (size_t i = 0; i < entries_.size();) {
        if (entries_[i].key == full)
            entries_.erase(entries_.begin() + (long)i);
        else
            i++;
    }
    Entry e;
    e.key = std::move(full);
    e.refs = refs;                    /* borrowed Doc* */
    entries_.push_back(std::move(e));
    while ((int)entries_.size() > max_size_)
        entries_.erase(entries_.begin());   /* oldest first */
}

QueryCache &Database::enable_query_cache(int max_size)
{
    if (!query_cache_)
        query_cache_ = std::make_unique<QueryCache>(max_size);
    else
        query_cache_->enabled = true;   /* size kept (python) */
    return *query_cache_;
}

void Database::disable_query_cache()
{
    if (query_cache_) query_cache_->enabled = false;
}

void Database::invalidate_cache(const std::string& collection)
{
    if (query_cache_) query_cache_->invalidate(collection);
}

/* ============================================================
 * Collection
 * ============================================================ */

Collection::Collection(const std::string& name, Database *db)
    : name_(name), db_(db)
{
}

/* Hooks (python HookManager) */

void Collection::before(const std::string& op, DocHook fn)
{
    if (fn) before_hooks_.emplace_back("before_" + op, std::move(fn));
}

void Collection::after(const std::string& op, VoidHook fn)
{
    if (fn) after_hooks_.emplace_back("after_" + op, std::move(fn));
}

void Collection::before_update_ops(OpsHook fn)
{
    if (fn) ops_hooks_.push_back(std::move(fn));
}

std::optional<Doc> Collection::run_before(const std::string& event,
                                          Doc& d)
{
    for (auto& [ev, fn] : before_hooks_) {
        if (ev != event) continue;
        std::optional<Doc> repl = fn(d);   /* may throw -> abort */
        if (repl) return repl;
    }
    return std::nullopt;
}

void Collection::run_after(const std::string& event, Doc& d)
{
    for (auto& [ev, fn] : after_hooks_) {
        if (ev != event) continue;
        fn(d);                            /* may throw -> abort */
    }
}

void Collection::run_before_ops(const std::vector<Op>& ops)
{
    for (auto& fn : ops_hooks_)
        fn(ops);                          /* may throw -> abort */
}

/* Insert */

Doc &Collection::insert(const Doc& doc)
{
    Doc d = doc.clone();
    /* python: before_insert runs on the copy BEFORE the id is
     * assigned (the hook may substitute the document) */
    if (auto repl = run_before("before_insert", d))
        d = std::move(*repl);
    d.id_ = next_id_++;
    /* set the _id field directly (friend): the public setter would
     * refuse because id_ is already assigned */
    d.set_value("_id", static_cast<int64_t>(d.id_));
    /* python: hooks -> id -> schema validate -> store */
    validate_schema_(d, true);   /* throws -> clone discarded */
    /* unique indexes first — python raises BEFORE storing the doc */
    indexes_before_insert_(d);   /* throws UniqueError -> discarded */
    docs_.push_back(std::make_unique<Doc>(std::move(d)));
    indexes_after_insert_(*docs_.back());
    if (db_) db_->invalidate_cache(name_);
    auto_save();
    /* python: after_insert observes the stored doc (exceptions
     * propagate AFTER the insert — the doc stays) */
    run_after("after_insert", *docs_.back());
    return *docs_.back();
}

std::vector<int64_t> Collection::insert_many(const std::vector<Doc>& docs)
{
    std::vector<int64_t> ids;
    ids.reserve(docs.size());
    /* One save for the whole batch (item: ne pas sauver après chaque
     * insert dans insert_many). */
    bool wrap = false;
    if (db_ && db_->auto_save_enabled() && db_->batch_depth_ == 0 &&
        !db_->read_only_) {
        db_->begin_batch();
        wrap = true;
    }
    try {
        for (const auto& doc : docs) {
            Doc &ins = insert(doc);
            ids.push_back(ins.id());
        }
    } catch (...) {
        /* a throwing hook must not leave the batch depth stuck */
        if (wrap) db_->end_batch();
        throw;
    }
    if (wrap) db_->end_batch();
    return ids;
}

/* ------------------------------------------------------------ */
/* Schema + light foreign keys (python schema.py parity)        */
/* ------------------------------------------------------------ */

namespace {

bool spec_check_type(const Value &v, ValType t)
{
    switch (t) {
    case ValType::Int:    return std::holds_alternative<int64_t>(v);
    case ValType::Double: return std::holds_alternative<int64_t>(v) ||
                               std::holds_alternative<double>(v);
    case ValType::Bool:   return std::holds_alternative<bool>(v);
    case ValType::Null:   return std::holds_alternative<std::nullptr_t>(v);
    case ValType::String: return std::holds_alternative<std::string>(v);
    case ValType::Object:
        return std::holds_alternative<std::shared_ptr<Doc>>(v);
    case ValType::Array:
        return std::holds_alternative<std::shared_ptr<ValueArray>>(v);
    }
    return false;
}

bool is_null_value(const Value &v)
{
    return std::holds_alternative<std::nullptr_t>(v);
}

const char *val_name(const Value &v)
{
    if (is_null_value(v)) return "NoneType";
    if (std::holds_alternative<bool>(v))   return "bool";
    if (std::holds_alternative<int64_t>(v)) return "int";
    if (std::holds_alternative<double>(v))  return "float";
    if (std::holds_alternative<std::string>(v)) return "str";
    if (std::holds_alternative<std::shared_ptr<Doc>>(v)) return "dict";
    return "list";
}

const char *type_name(ValType t)
{
    switch (t) {
    case ValType::Null:   return "NoneType";
    case ValType::Bool:   return "bool";
    case ValType::Int:    return "int";
    case ValType::Double: return "float";
    case ValType::String: return "str";
    case ValType::Object: return "dict";
    case ValType::Array:  return "list";
    }
    return "?";
}

std::string spec_type_desc(const std::vector<ValType> &ts)
{
    if (ts.empty()) return "any";
    std::string out;
    for (size_t i = 0; i < ts.size(); i++) {
        if (i) out += "/";
        out += type_name(ts[i]);
    }
    return out;
}

} /* anonymous namespace */

Collection &Collection::schema(
    const std::vector<std::pair<std::string, FieldSpec>> &spec)
{
    for (const auto &entry : spec) {
        const std::string &field = entry.first;
        const FieldSpec &fs = entry.second;
        /* python: default validated against the type at
         * declaration (QueryError -> invalid_argument) */
        if (fs.has_default && !fs.types.empty()) {
            bool ok = false;
            for (ValType t : fs.types)
                if (spec_check_type(fs.default_value, t)) { ok = true; break; }
            if (!ok)
                throw std::invalid_argument(
                    "default for field '" + field +
                    "' does not match type " + spec_type_desc(fs.types));
        }
        /* re-declaring replaces the rule (python dict semantics) */
        for (auto it = schema_rules_.begin(); it != schema_rules_.end(); )
            it = (it->field == field) ? schema_rules_.erase(it) : it + 1;
        schema_rules_.push_back(FieldRule{field, fs});
    }
    return *this;
}

Collection &Collection::foreign_key(const std::string &field,
                                    const std::string &ref_collection,
                                    const std::string &ref_field)
{
    fks_.push_back(FkDef{field, ref_collection, ref_field});
    return *this;
}

std::vector<std::string> Collection::schema_fields() const
{
    std::vector<std::string> out;
    out.reserve(schema_rules_.size());
    for (const auto &r : schema_rules_) out.push_back(r.field);
    return out;
}

void Collection::validate_schema_(Doc &doc, bool inserting) const
{
    for (const auto &rule : schema_rules_) {
        const FieldSpec &fs = rule.spec;
        const Value *pv = doc.find_val(rule.field);
        bool absent = (pv == nullptr);
        bool is_null = pv && is_null_value(*pv);

        if (absent || is_null) {
            if (inserting) {
                /* python: absent OR None both get the default */
                if (fs.has_default) {
                    doc.set_value(rule.field, fs.default_value);
                    pv = doc.find_val(rule.field);
                    is_null = pv && is_null_value(*pv);
                    if (pv == nullptr) continue;   /* unreachable */
                } else if (fs.required) {
                    throw ConstraintError(
                        "missing required field '" + rule.field + "'");
                } else {
                    continue;
                }
            } else {
                /* update: absent -> skip; None + !required -> skip;
                 * None + required -> error                    */
                if (absent || !fs.required) continue;
                throw ConstraintError(
                    "field '" + rule.field + "' cannot be None");
            }
        }

        const Value &v = *pv;
        if (is_null_value(v)) {
            if (fs.required)
                throw ConstraintError(
                    "field '" + rule.field + "' cannot be None");
            continue;
        }
        if (!fs.types.empty()) {
            bool ok = false;
            for (ValType t : fs.types)
                if (spec_check_type(v, t)) { ok = true; break; }
            if (!ok)
                throw ConstraintError(
                    "field '" + rule.field + "' expects " +
                    spec_type_desc(fs.types) + ", got " + val_name(v));
        }
        if (!fs.allowed.empty()) {
            bool in = false;
            for (const auto &a : fs.allowed)
                if (value_eq(v, a)) { in = true; break; }
            if (!in)
                throw ConstraintError(
                    "field '" + rule.field +
                    "' value not in allowed list");
        }
        if (fs.check && !fs.check(v))
            throw ConstraintError(
                "field '" + rule.field + "' failed check");
    }

    /* light foreign keys: insert/update only, no cascade */
    for (const auto &fk : fks_) {
        const Value *pv = doc.find_val(fk.field);
        if (!pv || is_null_value(*pv)) continue;   /* no check */
        bool found = false;
        if (db_) {
            const Collection *ref = db_->find_collection(fk.ref_collection);
            if (ref) {
                for (const auto &rd : ref->docs_) {
                    const Value *rv = rd->find_val(fk.ref_field);
                    if (rv && value_eq(*rv, *pv)) { found = true; break; }
                }
            }
        }
        if (!found)
            throw ConstraintError(
                "foreign key '" + fk.field + "' -> " +
                fk.ref_collection + "." + fk.ref_field +
                " does not exist");
    }
}

/* Find — mutable */

Doc *Collection::get(int id)
{
    for (auto& doc : docs_)
        if (doc->id_ == id) return doc.get();
    return nullptr;
}

Doc *Collection::find_one(const Doc& query)
{
    std::vector<Doc *> candidates;
    if (index_lookup_(query, candidates)) {
        for (Doc *d : candidates)
            if (matches(*d, query)) return d;
        return nullptr;
    }
    for (auto& doc : docs_)
        if (matches(*doc, query)) return doc.get();
    return nullptr;
}

std::vector<Doc*> Collection::find(const Doc& query)
{
    /* Query cache (python find() parity): document conditions only */
    std::string ckey = detail_json_write_doc(query);
    if (db_ && db_->query_cache()) {
        std::vector<Doc*> out;
        if (db_->query_cache()->get(name_, ckey, out))
            return out;
    }
    auto results = find_indexed_(query);
    if (db_ && db_->query_cache())
        db_->query_cache()->put(name_, ckey, results);
    return results;
}

std::vector<Doc*> Collection::find_all()
{
    return collect([](const Doc&) { return true; });
}

bool Collection::exists(const Doc& query)
{
    return find_one(query) != nullptr;
}

/* Find — const */

const Doc *Collection::get(int id) const
{
    for (auto& doc : docs_)
        if (doc->id_ == id) return doc.get();
    return nullptr;
}

const Doc *Collection::find_one(const Doc& query) const
{
    for (auto& doc : docs_)
        if (matches(*doc, query)) return doc.get();
    return nullptr;
}

std::vector<const Doc*> Collection::find(const Doc& query) const
{
    std::string ckey = detail_json_write_doc(query);
    if (db_ && db_->query_cache()) {
        std::vector<Doc*> tmp;
        if (db_->query_cache()->get(name_, ckey, tmp)) {
            std::vector<const Doc*> out(tmp.begin(), tmp.end());
            return out;
        }
    }
    auto results =
        collect([&](const Doc& d) { return matches(d, query); });
    if (db_ && db_->query_cache()) {
        /* the underlying docs are non-const (live handles) */
        std::vector<Doc*> tmp;
        tmp.reserve(results.size());
        for (const Doc *cd : results)
            tmp.push_back(const_cast<Doc *>(cd));
        db_->query_cache()->put(name_, ckey, tmp);
    }
    return results;
}

std::vector<const Doc*> Collection::find_all() const
{
    return collect([](const Doc&) { return true; });
}

bool Collection::exists(const Doc& query) const
{
    return find_one(query) != nullptr;
}

bool Collection::exists_id(int id) const
{
    return get(id) != nullptr;
}

/* Simple comparisons (item: comparateurs) */

namespace {

bool cmp_numeric(const Doc& d, const std::string& field, double bound, int op)
{
    auto t = d.get_type(field);
    if (t != ValType::Int && t != ValType::Double) return false;
    double v = d.get_dbl(field);
    switch (op) {
        case 0: return v >  bound;   /* gt  */
        case 1: return v >= bound;   /* gte */
        case 2: return v <  bound;   /* lt  */
        case 3: return v <= bound;   /* lte */
        default: return false;
    }
}

} /* anonymous namespace */

std::vector<Doc*> Collection::find_gt(const std::string& field, double bound)
{
    return collect([&](const Doc& d) { return cmp_numeric(d, field, bound, 0); });
}
std::vector<Doc*> Collection::find_gte(const std::string& field, double bound)
{
    return collect([&](const Doc& d) { return cmp_numeric(d, field, bound, 1); });
}
std::vector<Doc*> Collection::find_lt(const std::string& field, double bound)
{
    return collect([&](const Doc& d) { return cmp_numeric(d, field, bound, 2); });
}
std::vector<Doc*> Collection::find_lte(const std::string& field, double bound)
{
    return collect([&](const Doc& d) { return cmp_numeric(d, field, bound, 3); });
}
std::vector<Doc*> Collection::find_contains(const std::string& field,
                                            const std::string& substr)
{
    return collect([&](const Doc& d) {
        auto s = d.try_get_str(field);
        return s && s->find(substr) != std::string_view::npos;
    });
}
std::vector<Doc*> Collection::find_has(const std::string& field)
{
    return collect([&](const Doc& d) { return d.has(field); });
}

std::vector<const Doc*> Collection::find_gt(const std::string& field, double bound) const
{
    return collect([&](const Doc& d) { return cmp_numeric(d, field, bound, 0); });
}
std::vector<const Doc*> Collection::find_gte(const std::string& field, double bound) const
{
    return collect([&](const Doc& d) { return cmp_numeric(d, field, bound, 1); });
}
std::vector<const Doc*> Collection::find_lt(const std::string& field, double bound) const
{
    return collect([&](const Doc& d) { return cmp_numeric(d, field, bound, 2); });
}
std::vector<const Doc*> Collection::find_lte(const std::string& field, double bound) const
{
    return collect([&](const Doc& d) { return cmp_numeric(d, field, bound, 3); });
}
std::vector<const Doc*> Collection::find_contains(const std::string& field,
                                                  const std::string& substr) const
{
    return collect([&](const Doc& d) {
        auto s = d.try_get_str(field);
        return s && s->find(substr) != std::string_view::npos;
    });
}
std::vector<const Doc*> Collection::find_has(const std::string& field) const
{
    return collect([&](const Doc& d) { return d.has(field); });
}

/* find with sort / limit / offset (item: tri et limite) */

namespace {

/* Total order: missing/Null < Bool < numbers < String; ints and doubles
 * compare numerically; ties broken by _id (deterministic). */
int val_rank(const Value& v)
{
    if (std::holds_alternative<std::nullptr_t>(v)) return 0;
    if (std::holds_alternative<bool>(v))           return 1;
    if (std::holds_alternative<int64_t>(v))        return 2;
    if (std::holds_alternative<double>(v))         return 2;
    if (std::holds_alternative<std::string>(v))    return 3;
    if (std::holds_alternative<std::shared_ptr<Doc>>(v)) return 4;
    if (std::holds_alternative<std::shared_ptr<ValueArray>>(v))
        return 5;
    return 0;
}

int cmp_total(const Doc& a, const Doc& b, const std::string& field)
{
    const Value *va = nullptr;
    const Value *vb = nullptr;
    for (const auto& [k, v] : a.fields())
        if (k == field) { va = &v; break; }
    for (const auto& [k, v] : b.fields())
        if (k == field) { vb = &v; break; }
    static const Value null_val = nullptr;
    if (!va) va = &null_val;
    if (!vb) vb = &null_val;

    int ra = val_rank(*va);
    int rb = val_rank(*vb);
    if (ra != rb) return ra < rb ? -1 : 1;
    int c = 0;
    if (ra == 1) {
        bool x = std::get<bool>(*va), y = std::get<bool>(*vb);
        c = (x == y) ? 0 : (x < y ? -1 : 1);
    } else if (ra == 2) {
        double x = std::holds_alternative<int64_t>(*va)
                       ? static_cast<double>(std::get<int64_t>(*va))
                       : std::get<double>(*va);
        double y = std::holds_alternative<int64_t>(*vb)
                       ? static_cast<double>(std::get<int64_t>(*vb))
                       : std::get<double>(*vb);
        c = (x < y) ? -1 : (x > y ? 1 : 0);
    } else if (ra == 3) {
        c = std::get<std::string>(*va).compare(std::get<std::string>(*vb));
        if (c > 0) c = 1; else if (c < 0) c = -1;
    } else if (ra == 4 || ra == 5) {
        /* nested payloads: python cannot order dict/list either —
         * treat as equal so the _id tiebreak keeps things stable */
        c = 0;
    }
    if (c == 0) {
        int ia = a.id(), ib = b.id();
        c = (ia < ib) ? -1 : (ia > ib ? 1 : 0);
    }
    return c;
}

template <class P>
void apply_options(std::vector<P>& results, const FindOptions& opts)
{
    if (!opts.sort_by.empty() && results.size() > 1) {
        std::stable_sort(results.begin(), results.end(),
            [&opts](P x, P y) {
                int c = cmp_total(*x, *y, opts.sort_by);
                return opts.sort_desc ? (c > 0) : (c < 0);
            });
    }
    int n = static_cast<int>(results.size());
    int start = 0;
    if (opts.offset > 0) start = std::min(opts.offset, n);
    int end = n;
    if (opts.limit >= 0 && start + opts.limit < n) end = start + opts.limit;
    if (start > 0 || end < n) {
        std::vector<P> sliced(results.begin() + start, results.begin() + end);
        results = std::move(sliced);
    }
}

} /* anonymous namespace */

std::vector<Doc*> Collection::find(const Doc& query, const FindOptions& opts)
{
    /* options are part of the key (python options tuple) */
    std::string ckey = detail_json_write_doc(query) + '\x1f' +
        opts.sort_by + '\x1f' + (opts.sort_desc ? '1' : '0') +
        '\x1f' + std::to_string(opts.limit) +
        '\x1f' + std::to_string(opts.offset);
    if (db_ && db_->query_cache()) {
        std::vector<Doc*> out;
        if (db_->query_cache()->get(name_, ckey, out))
            return out;
    }
    auto results = find(query);   /* raw scan (base key cached too) */
    apply_options(results, opts);
    if (db_ && db_->query_cache())
        db_->query_cache()->put(name_, ckey, results);
    return results;
}

std::vector<const Doc*> Collection::find(const Doc& query,
                                         const FindOptions& opts) const
{
    std::string ckey = detail_json_write_doc(query) + '\x1f' +
        opts.sort_by + '\x1f' + (opts.sort_desc ? '1' : '0') +
        '\x1f' + std::to_string(opts.limit) +
        '\x1f' + std::to_string(opts.offset);
    if (db_ && db_->query_cache()) {
        std::vector<Doc*> tmp;
        if (db_->query_cache()->get(name_, ckey, tmp)) {
            std::vector<const Doc*> out(tmp.begin(), tmp.end());
            return out;
        }
    }
    auto results = find(query);
    apply_options(results, opts);
    if (db_ && db_->query_cache()) {
        std::vector<Doc*> tmp;
        tmp.reserve(results.size());
        for (const Doc *cd : results)
            tmp.push_back(const_cast<Doc *>(cd));
        db_->query_cache()->put(name_, ckey, tmp);
    }
    return results;
}

/* Update */

int Collection::update(const Doc& query, const Doc& data)
{
    int updated = 0;
    for (auto& doc : docs_) {
        if (matches(*doc, query)) {
            /* python _apply_update: per-doc payload copy through
             * before_update, merge, then after_update observes the
             * committed doc. A throwing hook aborts; earlier docs
             * stay committed (python exception semantics). */
            Doc payload = data;
            if (auto repl = run_before("before_update", payload))
                payload = std::move(*repl);
            if (!schema_rules_.empty() || !fks_.empty()) {
                /* validate the candidate — no half-applied update */
                Doc cand = *doc;
                merge(cand, payload);
                validate_schema_(cand, false);
                *doc = std::move(cand);
            } else {
                merge(*doc, payload);
            }
            updated++;
            if (db_) db_->invalidate_cache(name_);
            run_after("after_update", *doc);
        }
    }
    if (updated > 0) {
        indexes_rebuild_();      /* throws — docs stay committed */
        auto_save();
    }
    return updated;
}

bool Collection::update_by_id(int id, const Doc& data)
{
    Doc *doc = get(id);
    if (!doc) return false;
    Doc payload = data;
    if (auto repl = run_before("before_update", payload))
        payload = std::move(*repl);
    if (!schema_rules_.empty() || !fks_.empty()) {
        Doc cand = *doc;
        merge(cand, payload);
        validate_schema_(cand, false);
        *doc = std::move(cand);
    } else {
        merge(*doc, payload);
    }
    if (db_) db_->invalidate_cache(name_);
    run_after("after_update", *doc);
    indexes_rebuild_();          /* throws — doc stays committed */
    auto_save();
    return true;
}

/* Delete */

int Collection::remove(const Doc& query)
{
    int deleted = 0;
    auto it = docs_.begin();
    while (it != docs_.end()) {
        if (matches(**it, query)) {
            /* before_delete: return discarded (python ignores it),
             * in-place mutations still apply */
            std::ignore = run_before("before_delete", **it);
            std::unique_ptr<Doc> victim = std::move(*it);
            it = docs_.erase(it);
            indexes_remove_(*victim);
            deleted++;
            if (db_) db_->invalidate_cache(name_);
            /* after_delete sees the removed-but-alive doc */
            run_after("after_delete", *victim);
        } else {
            ++it;
        }
    }
    if (deleted > 0) auto_save();
    return deleted;
}

bool Collection::remove_by_id(int id)
{
    auto it = std::find_if(docs_.begin(), docs_.end(),
        [id](const auto& doc) { return doc->id_ == id; });
    if (it == docs_.end()) return false;
    std::ignore = run_before("before_delete", **it);
    std::unique_ptr<Doc> victim = std::move(*it);
    docs_.erase(it);
    indexes_remove_(*victim);
    if (db_) db_->invalidate_cache(name_);
    run_after("after_delete", *victim);
    auto_save();
    return true;
}

void Collection::clear()
{
    if (docs_.empty()) return;
    docs_.clear();
    indexes_clear_();
    if (db_) db_->invalidate_cache(name_);
    auto_save();
}

/* Matching / Merging */

namespace {

/* Resolve a query key on a document: dot paths walk into nested
 * OBJECTS only (python _resolve semantics — list indices are not
 * reachable from a query). Returns nullptr when missing. */
const Value *field_lookup(const Doc &doc, const std::string &name)
{
    for (const auto &[k, v] : doc.fields())
        if (k == name) return &v;
    return nullptr;
}

const Value *resolve_query_key(const Doc &doc, const std::string &key)
{
    const auto dot = key.find('.');
    if (dot == std::string::npos) return field_lookup(doc, key);

    const Value *cur = field_lookup(doc, key.substr(0, dot));
    size_t pos = dot;
    while (cur) {
        const auto next = key.find('.', pos + 1);
        const std::string part =
                (next == std::string::npos) ? key.substr(pos + 1)
                                            : key.substr(pos + 1,
                                                         next - pos - 1);
        const auto *obj = std::get_if<std::shared_ptr<Doc>>(cur);
        if (!obj || !*obj) return nullptr;
        cur = field_lookup(**obj, part);
        if (next == std::string::npos) break;
        pos = next;
    }
    return cur;
}

} /* anonymous namespace */

bool Collection::matches(const Doc& doc, const Doc& query)
{
    if (query.fields_.empty()) return true;
    for (const auto& [key, val] : query.fields_) {
        const auto *dv = resolve_query_key(doc, key);
        if (!dv) return false;
        if (!value_eq(*dv, val)) return false;
    }
    return true;
}

void Collection::merge(Doc& target, const Doc& data)
{
    for (const auto& [key, val] : data.fields_) {
        if (key == "_id") continue;   /* _id is immutable */
        target.set_value(key, val);
    }
}

void Collection::auto_save()
{
    if (!db_) return;
    db_->dirty_ = true;
    if (db_->auto_save_enabled() && db_->batch_depth_ == 0 &&
        !db_->read_only_ && (!db_->path_.empty() || db_->storage_))
        db_->save();
}

/* Aggregations (const) */

int64_t Collection::min_int(const std::string& field) const
{
    int64_t result = 0;
    bool found = false;
    for (auto& doc : docs_) {
        if (doc->has(field)) {
            auto t = doc->get_type(field);
            if (t != ValType::Int && t != ValType::Double) continue;
            int64_t v = doc->get_int(field);
            if (!found || v < result) { result = v; found = true; }
        }
    }
    return result;
}

int64_t Collection::max_int(const std::string& field) const
{
    int64_t result = 0;
    bool found = false;
    for (auto& doc : docs_) {
        if (doc->has(field)) {
            auto t = doc->get_type(field);
            if (t != ValType::Int && t != ValType::Double) continue;
            int64_t v = doc->get_int(field);
            if (!found || v > result) { result = v; found = true; }
        }
    }
    return result;
}

double Collection::avg(const std::string& field) const
{
    double sum = 0.0;
    int n = 0;
    for (auto& doc : docs_) {
        if (doc->has(field)) {
            auto type = doc->get_type(field);
            if (type == ValType::Int || type == ValType::Double) {
                sum += doc->get_dbl(field);
                n++;
            }
        }
    }
    return n > 0 ? sum / n : 0.0;
}

int64_t Collection::sum_int(const std::string& field) const
{
    int64_t sum = 0;
    for (auto& doc : docs_)
        if (doc->has(field)) {
            auto t = doc->get_type(field);
            if (t == ValType::Int || t == ValType::Double)
                sum += doc->get_int(field);
        }
    return sum;
}

/* ============================================================
 * Database
 * ============================================================ */

/* ============================================================
 * Atomic file write — tmp file + flush/fsync + rename.
 * A crash during save can never leave a truncated JSON file.
 * ============================================================
 */

static bool write_atomic(const std::string& path, const std::string& content,
                         bool backup)
{
    namespace fs = std::filesystem;
    fs::path target(path);
    fs::path tmp = target;
    tmp += ".tmp";

    /* Optional backup of the previous file (item: backup automatique) */
    if (backup) {
        std::error_code ec;
        if (fs::is_regular_file(target, ec)) {
            fs::path bak = target;
            bak += ".bak";
            fs::copy_file(target, bak,
                          fs::copy_options::overwrite_existing, ec);
        }
    }

    std::FILE *f = std::fopen(tmp.string().c_str(), "wb");
    if (!f) return false;
    bool ok = true;
    if (std::fwrite(content.data(), 1, content.size(), f) != content.size())
        ok = false;
    if (ok && std::fflush(f) != 0) ok = false;
    if (ok) {
#ifdef _WIN32
        if (_commit(_fileno(f)) != 0) ok = false;
#else
        if (fsync(fileno(f)) != 0) ok = false;
#endif
    }
    if (std::fclose(f) != 0) ok = false;
    if (ok) {
#ifdef _WIN32
        std::error_code ec;
        fs::remove(target, ec); /* rename cannot overwrite on Windows */
#endif
        std::error_code ec;
        fs::rename(tmp, target, ec);
        if (ec) ok = false;
    }
    if (!ok) {
        std::error_code ec;
        fs::remove(tmp, ec);
    }
    return ok;
}

/* ---------- FileStorage (python JSONStorage) ---------- */

FileStorage::FileStorage(std::string path, bool backup)
    : path_(std::move(path)), backup_(backup) {}

std::optional<std::string> FileStorage::load()
{
    namespace fs = std::filesystem;
    std::error_code ec;
    if (path_.empty() || !fs::exists(path_, ec)) return std::nullopt;
    std::ifstream in(path_);
    if (!in) return std::nullopt;
    std::string text((std::istreambuf_iterator<char>(in)),
                      std::istreambuf_iterator<char>());
    if (text.empty()) return std::nullopt;
    return text;
}

bool FileStorage::save(const std::string &json)
{
    if (path_.empty()) return false;
    return write_atomic(path_, json, backup_);
}

long long FileStorage::stamp() const
{
    namespace fs = std::filesystem;
    std::error_code ec;
    if (path_.empty() || !fs::exists(path_, ec)) return 0;
    auto ftime = fs::last_write_time(path_, ec);
    if (ec) return 0;
    long long sz = static_cast<long long>(fs::file_size(path_, ec));
    long long ns = static_cast<long long>(ftime.time_since_epoch().count());
    return ns ^ (sz << 24);
}

/* ---------- CachingStorage (python CachingMiddleware) ---------- */

CachingStorage::CachingStorage(std::shared_ptr<Storage> inner)
    : inner_(std::move(inner)) {}

std::optional<std::string> CachingStorage::load()
{
    if (!inner_) return std::nullopt;   /* unbound (python error) */
    long long st = inner_->stamp();
    if (has_ && st == cached_stamp_) return cache_;
    auto data = inner_->load();
    cache_ = data;                      /* nullopt = no data */
    has_ = true;
    cached_stamp_ = inner_->stamp();
    return cache_;
}

bool CachingStorage::save(const std::string &json)
{
    if (!inner_) return false;          /* unbound (python error) */
    if (!inner_->save(json)) return false;
    cache_ = json;
    has_ = true;
    cached_stamp_ = inner_->stamp();
    return true;
}

long long CachingStorage::stamp() const
{
    if (!inner_) return -1;
    return inner_->stamp();
}

void CachingStorage::invalidate()
{
    cache_.reset();
    has_ = false;
    cached_stamp_ = 0;
}

Database::~Database()
{
    /* Flush pending changes on destruction whatever the auto_save
     * mode (auto_save only controls WHEN saves happen, not the final
     * flush). Read-only and clean dbs are skipped. Failure here is
     * silent by design (dtor must not throw); observe with
     * save()/last_save_ok() in normal flow. */
    if ((!path_.empty() || storage_) && dirty_ && !read_only_)
        save();
#ifndef _WIN32
    if (lock_fd_ >= 0) {
        ::flock(lock_fd_, LOCK_UN);
        ::close(lock_fd_);
        lock_fd_ = -1;
    }
#endif
}

void Database::stamp_refresh()
{
    if (path_.empty()) {
        stamp_valid_ = false;
        return;
    }
    struct stat st;
    if (stat(path_.c_str(), &st) != 0) {
        stamp_valid_ = false;
        return;
    }
    stamp_valid_ = true;
#ifdef _WIN32
    stamp_mtime_ns_ = static_cast<long long>(st.st_mtime) * 1000000000LL;
#else
    stamp_mtime_ns_ = static_cast<long long>(st.st_mtime) * 1000000000LL
        + static_cast<long long>(st.st_mtim.tv_nsec);
#endif
    stamp_size_ = static_cast<long long>(st.st_size);
}

long long Database::size() const
{
    if (path_.empty()) return 0;
    struct stat st;
    if (stat(path_.c_str(), &st) != 0) return 0;
    return static_cast<long long>(st.st_size);
}

bool Database::changed_externally() const
{
    if (path_.empty() || !stamp_valid_) return false;
    struct stat st;
    if (stat(path_.c_str(), &st) != 0) return true;   /* vanished */
#ifdef _WIN32
    long long mtime_ns = static_cast<long long>(st.st_mtime) * 1000000000LL;
#else
    long long mtime_ns = static_cast<long long>(st.st_mtime) * 1000000000LL
        + static_cast<long long>(st.st_mtim.tv_nsec);
#endif
    return mtime_ns != stamp_mtime_ns_
        || static_cast<long long>(st.st_size) != stamp_size_;
}

std::unique_ptr<Database> Database::open(const std::string& path)
{
    return open(path, OpenOptions{});
}

std::unique_ptr<Database> Database::open(const std::string& path,
                                         bool pretty, bool auto_save)
{
    OpenOptions opts;
    opts.pretty = pretty;
    opts.auto_save = auto_save;
    return open(path, opts);
}

namespace {

struct MigStep {
    int              from_v;
    int              to_v;
    Database::MigrateFn fn;
};

/* Process-global like python's class-level UTinyDB._migrations. */
std::vector<MigStep> &migration_registry()
{
    static std::vector<MigStep> reg;
    return reg;
}

const MigStep *find_migration(int from_v)
{
    for (const auto &st : migration_registry())
        if (st.from_v == from_v) return &st;
    return nullptr;
}

}   /* namespace */

std::unique_ptr<Database> Database::open(const std::string& path,
                                         const OpenOptions& opts)
{
    if (opts.codec == Codec::Encrypt && opts.passphrase.empty())
        return nullptr;   /* EncryptionMiddleware requires a passphrase */
    auto db = std::unique_ptr<Database>(new Database());
    db->path_ = path;
    db->codec_ = opts.codec;
    db->passphrase_ = opts.passphrase;
    db->pretty_ = opts.pretty;
    db->auto_save_ = opts.auto_save;
    db->backup_ = opts.backup;
    db->read_only_ = opts.read_only;
    db->max_file_bytes_ = opts.max_file_bytes > 0
        ? opts.max_file_bytes : DEFAULT_MAX_FILE_BYTES;
    if (opts.file_lock) {
#ifndef _WIN32
        std::string lp = path + ".lock";
        int fd = ::open(lp.c_str(), O_RDWR | O_CREAT, 0644);
        if (fd >= 0 && ::flock(fd, LOCK_EX | LOCK_NB) == 0) {
            db->lock_fd_ = fd;
        } else {
            if (fd >= 0) ::close(fd);
            throw StorageError("storage: file lock held: " + lp);
        }
#else
        /* advisory locking is POSIX-only (documented) */
#endif
    }
    LoadResult r = db->load_from_file();
    if (r == LoadResult::Unusable)
        return nullptr;   /* path cannot be used as a database file */
    db->dirty_ = false;
    db->stamp_refresh();
    if (opts.auto_migrate) {
        /* Walk the registered chain as far as it goes (python
         * auto_migrate=True with FORMAT_VERSION = chain end; no
         * registrations = no-op). A bad step fails the open. */
        try {
            for (;;) {
                const MigStep *st = find_migration(db->version_);
                if (!st) break;
                if (st->to_v <= db->version_) {
                    throw MigrationError("bad migration step");
                }
                db->migrate(st->to_v);
            }
        } catch (const std::exception &) {
            return nullptr;              /* open fails (python) */
        }
    }
    return db;
}

std::unique_ptr<Database> Database::open(std::shared_ptr<Storage> storage,
                                         const OpenOptions& opts)
{
    if (!storage) return nullptr;
    if (opts.codec != Codec::None)
        return nullptr;   /* codecs are file-only (python codec_requires_
                           * json_storage) */
    auto db = std::unique_ptr<Database>(new Database());
    db->storage_ = std::move(storage);
    db->pretty_ = opts.pretty;
    db->auto_save_ = opts.auto_save;
    db->backup_ = opts.backup;
    db->read_only_ = opts.read_only;
    db->max_file_bytes_ = opts.max_file_bytes > 0
        ? opts.max_file_bytes : DEFAULT_MAX_FILE_BYTES;
    LoadResult r = db->load_from_file();
    if (r == LoadResult::Unusable) return nullptr;
    db->dirty_ = false;
    if (opts.auto_migrate) {
        /* same chain walk as the path-based open (python
         * auto_migrate=True) */
        try {
            for (;;) {
                const MigStep *st = find_migration(db->version_);
                if (!st) break;
                if (st->to_v <= db->version_) {
                    throw MigrationError("bad migration step");
                }
                db->migrate(st->to_v);
            }
        } catch (const std::exception &) {
            return nullptr;              /* open fails (python) */
        }
    }
    return db;
}

std::unique_ptr<Database> Database::memory()
{
    auto db = std::unique_ptr<Database>(new Database());
    db->auto_save_ = false;
    return db;
}

/* Collection access */

Collection &Database::collection(const std::string& name)
{
    if (!valid_collection_name(name))
        throw std::invalid_argument(
            "invalid collection name (empty, reserved, or bad charset): " + name);
    for (auto& col : collections_)
        if (col->name() == name) return *col;
    collections_.push_back(
        std::unique_ptr<Collection>(new Collection(name, this)));
    dirty_ = true;   /* a new collection must survive close() */
    return *collections_.back();
}

const Collection &Database::collection(const std::string& name) const
{
    for (auto& col : collections_)
        if (col->name() == name) return *col;
    throw std::out_of_range("collection does not exist: " + name);
}

Collection *Database::find_collection(const std::string& name) noexcept
{
    for (auto& col : collections_)
        if (col->name() == name) return col.get();
    return nullptr;
}

const Collection *Database::find_collection(const std::string& name) const noexcept
{
    for (auto& col : collections_)
        if (col->name() == name) return col.get();
    return nullptr;
}

void Database::drop(const std::string& name)
{
    auto it = std::find_if(collections_.begin(), collections_.end(),
        [&name](const auto& col) { return col->name() == name; });
    if (it != collections_.end()) {
        collections_.erase(it);
    invalidate_cache(name);
        dirty_ = true;
        if (auto_save_ && batch_depth_ == 0 && !read_only_)
            save();
    }
}

/* ---- Migrations (python db.migrate / @UTinyDB.migration) ---- */

int Database::max_supported_version()
{
    int max_v = FORMAT_VERSION;
    for (const auto &st : migration_registry())
        if (st.to_v > max_v) max_v = st.to_v;
    return max_v;
}

void Database::register_migration(int from_v, int to_v, MigrateFn fn)
{
    if (!fn || from_v < 1 || to_v <= from_v)
        throw std::invalid_argument(
            "bad migration step declaration (need 1 <= from < to)");
    for (auto &st : migration_registry()) {
        if (st.from_v == from_v) {       /* replace (python dict) */
            st.to_v = to_v;
            st.fn = std::move(fn);
            return;
        }
    }
    migration_registry().push_back(
        MigStep{from_v, to_v, std::move(fn)});
}

void Database::clear_migrations()
{
    migration_registry().clear();
}

int Database::migrate(int target, MigrateFn fn)
{
    if (target < version_) {
        throw MigrationError(
            "cannot migrate downwards (v" + std::to_string(version_)
            + " -> v" + std::to_string(target) + ")");
    }
    if (target == version_) {
        return version_;
    }
    if (fn) {
        /* one-shot (python migrate(target, fn)) */
        fn(*this);
        version_ = target;
        dirty_ = true;                   /* persisted on save/close */
        return target;
    }
    /* chain: registered steps in order until target */
    int current = version_;
    while (current < target) {
        const MigStep *st = find_migration(current);
        if (!st) {
            throw MigrationError(
                "no migration registered from v"
                + std::to_string(current) + " (target v"
                + std::to_string(target) + ")");
        }
        if (st->to_v <= current || st->to_v > target) {
            throw MigrationError(
                "bad migration step v" + std::to_string(current)
                + " -> v" + std::to_string(st->to_v)
                + " for target v" + std::to_string(target));
        }
        st->fn(*this);
        current = st->to_v;
        version_ = current;
        dirty_ = true;
    }
    return version_;
}

/* Persistence */

bool Database::save()
{
    if (path_.empty() && !storage_) {
        /* in-memory: nothing to persist — not an error */
        dirty_ = false;
        last_save_ok_ = true;
        return true;
    }
    if (read_only_) {
        last_save_ok_ = false;
        return false;
    }
    std::string json = detail_json_write(*this, pretty_);
    bool ok;
    if (storage_) {
        /* custom backend receives the raw JSON text (codecs are
         * file-only — python codec_requires_json_storage) */
        ok = storage_->save(json);
    } else if (codec_ != Codec::None) {
        auto enc = detail::codecEncode(json, codec_, passphrase_);
        if (!enc) {
            last_save_ok_ = false;
            return false;
        }
        ok = write_atomic(path_, *enc, backup_);
    } else {
        ok = write_atomic(path_, json, backup_);
    }
    if (ok) {
        dirty_ = false;
        stamp_refresh();
    }
    last_save_ok_ = ok;
    return ok;
}

bool Database::reload()
{
    if (path_.empty() && !storage_) {
        dirty_ = false;
        return true;
    }
    collections_.clear();
    invalidate_cache("");          /* everything (python reload) */
    LoadResult r = load_from_file();
    if (r == LoadResult::Ok) {
        dirty_ = false;
        stamp_refresh();
        return true;
    }
    /* InvalidContent: collections_ already cleared -> predictable empty
     * state (documented). Unusable: also empty, reported as failure. */
    return false;
}

bool Database::export_to(const std::string& path)
{
    if (read_only_) return false;
    std::string json = detail_json_write(*this, pretty_);
    return write_atomic(path, json, backup_);
}

bool Database::compact()
{
    if (path_.empty()) {
        dirty_ = false;
        last_save_ok_ = true;
        return true;
    }
    if (read_only_) {
        last_save_ok_ = false;
        return false;
    }
    /* Canonical compact form regardless of the pretty setting. */
    std::string json = detail_json_write(*this, /*pretty=*/false);
    bool ok = write_atomic(path_, json, backup_);
    if (ok) dirty_ = false;
    last_save_ok_ = ok;
    return ok;
}

void Database::begin_batch()
{
    batch_depth_++;
}

bool Database::end_batch()
{
    if (batch_depth_ > 0) batch_depth_--;
    if (batch_depth_ == 0 && dirty_ && auto_save_ && !read_only_ &&
        (!path_.empty() || storage_))
        return save();
    return true;
}

Database::LoadResult Database::load_from_file()
{
    if (storage_) {
        auto text = storage_->load();
        if (!text || text->empty()) return LoadResult::Ok;  /* no data */
        bool parsed = false;
        try {
            parsed = detail_json_parse(*this, *text);
        } catch (...) {
            parsed = false;
        }
        return parsed ? LoadResult::Ok : LoadResult::InvalidContent;
    }
    if (path_.empty()) return LoadResult::Ok;
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!fs::exists(path_, ec)) {
        /* brand-new file: the parent directory must exist, otherwise
         * the path is unusable (open -> nullptr, fail fast) */
        fs::path parent = fs::path(path_).parent_path();
        if (!parent.empty() && !fs::is_directory(parent, ec))
            return LoadResult::Unusable;
        return LoadResult::Ok;                               /* new db */
    }
    if (!fs::is_regular_file(path_, ec)) return LoadResult::Unusable;
    long long sz = static_cast<long long>(fs::file_size(path_, ec));
    if (ec) return LoadResult::Unusable;
    if (sz > max_file_bytes_) return LoadResult::Unusable;  /* size guard */

    std::ifstream in(path_);
    if (!in) return LoadResult::Unusable;                   /* unreadable */
    std::string json((std::istreambuf_iterator<char>(in)),
                      std::istreambuf_iterator<char>());
    if (json.empty()) return LoadResult::Ok;
    if (codec_ != Codec::None) {
        auto dec = detail::codecDecode(json, codec_, passphrase_);
        if (!dec) return LoadResult::InvalidContent;  /* decode failed */
        json = *dec;
    }
    bool parsed = false;
    try {
        parsed = detail_json_parse(*this, json);
    } catch (...) {
        /* index restore violation (UniqueError) and any other throw
         * from eager restore follow the same documented policy as a
         * parse error: predictable state = empty database */
        parsed = false;
    }
    if (!parsed) {
        collections_.clear();
        pending_indexes_.clear();
        return LoadResult::InvalidContent;
    }
    return LoadResult::Ok;
}


/* ============================================================
 * JSONL + database import (python to_jsonl / from_jsonl /
 * Database.import_from parity)
 * ============================================================ */

bool Collection::to_jsonl(const std::string& path) const
{
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    for (const auto& d : docs_) {
        f << detail_json_write_doc(*d) << '\n';
    }
    return f.good();
}

int Collection::import_rows_(std::vector<std::unique_ptr<Doc>> rows,
                             ImportMode mode, bool preserve_id)
{
    if (mode == ImportMode::Replace) clear();

    auto taken = [this](int id) {
        for (const auto& d : docs_)
            if (d->id() == id) return true;
        return false;
    };

    int processed = 0;
    for (auto& row : rows) {
        if (!row) continue;
        std::optional<int64_t> given = row->try_get_int("_id");
        bool has_id = given && *given >= 1 &&
                      *given <= static_cast<int64_t>(INT32_MAX);
        int id = has_id ? static_cast<int>(*given) : 0;
        bool exists = has_id && taken(id);

        if (mode == ImportMode::Upsert && exists) {
            update_by_id(id, *row);
            processed++;
            continue;
        }
        if (mode == ImportMode::Merge && exists) {
            processed++;              /* keep existing document */
            continue;
        }

        if (preserve_id && has_id && !taken(id)) {
            row->id_ = id;            /* Collection is a friend */
            row->set_value("_id", static_cast<int64_t>(id));
            if (id >= next_id_) next_id_ = id + 1;
        } else {
            row->remove_field("_id");
            id = next_id_++;
            row->id_ = id;
            row->set_value("_id", static_cast<int64_t>(id));
        }
        indexes_before_insert_(*row);   /* unique: throws BEFORE store */
        docs_.push_back(std::move(row));
        indexes_after_insert_(*docs_.back());
        processed++;
    }
    if (processed > 0 && db_) db_->invalidate_cache(name_);
    auto_save();
    return processed;
}

int Collection::from_jsonl(const std::string& path,
                           ImportMode mode, bool preserve_id)
{
    if (mode != ImportMode::Merge && mode != ImportMode::Upsert &&
        mode != ImportMode::Replace)
        return -1;
    std::ifstream f(path, std::ios::binary);
    if (!f) return -1;

    std::vector<std::unique_ptr<Doc>> rows;
    std::string line;
    while (std::getline(f, line)) {
        /* trim (python line.strip()) */
        auto b = line.find_first_not_of(" \t\r\n");
        if (b == std::string::npos) continue;      /* blank line */
        auto e = line.find_last_not_of(" \t\r\n");
        std::string t = line.substr(b, e - b + 1);
        auto doc = detail_json_parse_doc(t);
        if (!doc) return -1;    /* invalid line: atomic, nothing applied */
        rows.push_back(std::move(doc));
    }
    if (f.bad()) return -1;
    return import_rows_(std::move(rows), mode, preserve_id);
}

bool Database::import_from(const std::string& path, ImportMode mode)
{
    if (mode != ImportMode::Merge && mode != ImportMode::Upsert &&
        mode != ImportMode::Replace)
        return false;
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    if (f.bad()) return false;

    /* parse into a temporary in-memory database (the parser enforces
     * the _id policy; the incoming _meta stays local) */
    auto tmp = Database::memory();
    if (!detail_json_parse(*tmp, ss.str())) return false;

    if (mode == ImportMode::Replace) {
        collections_.clear();       /* drops every table */
        invalidate_cache("");       /* every cached entry */
    }
    ImportMode row_mode = (mode == ImportMode::Upsert)
                              ? ImportMode::Upsert
                              : ImportMode::Merge;
    for (const auto& src : tmp->collections_) {
        const std::string& name = src->name();
        if (name == "_meta") continue;
        Collection& dst = collection(name);   /* creates if missing */
        std::vector<std::unique_ptr<Doc>> rows;
        rows.reserve(src->docs_.size());
        for (const auto& d : src->docs_)
            rows.push_back(std::make_unique<Doc>(*d));
        dst.import_rows_(std::move(rows), row_mode, true);
    }
    dirty_ = true;
    if (auto_save_enabled() && batch_depth_ == 0 &&
        !read_only_ && (!path_.empty() || storage_))
        save();
    return true;
}

} /* namespace utinydb */
