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

#ifndef _WIN32
  #include <unistd.h>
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

Doc Doc::clone() const
{
    Doc out;
    out.fields_ = fields_;
    out.id_ = id_;
    return out;
}

/* ============================================================
 * Collection
 * ============================================================ */

Collection::Collection(const std::string& name, Database *db)
    : name_(name), db_(db)
{
}

/* Insert */

Doc &Collection::insert(const Doc& doc)
{
    auto clone = std::make_unique<Doc>(doc.clone());
    clone->id_ = next_id_++;
    /* set the _id field directly (friend): the public setter would
     * refuse because id_ is already assigned */
    clone->set_value("_id", static_cast<int64_t>(clone->id_));
    docs_.push_back(std::move(clone));
    auto_save();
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
    for (const auto& doc : docs) {
        Doc &ins = insert(doc);
        ids.push_back(ins.id());
    }
    if (wrap) db_->end_batch();
    return ids;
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
    for (auto& doc : docs_)
        if (matches(*doc, query)) return doc.get();
    return nullptr;
}

std::vector<Doc*> Collection::find(const Doc& query)
{
    return collect([&](const Doc& d) { return matches(d, query); });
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
    return collect([&](const Doc& d) { return matches(d, query); });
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
    auto results = find(query);
    apply_options(results, opts);
    return results;
}

std::vector<const Doc*> Collection::find(const Doc& query,
                                         const FindOptions& opts) const
{
    auto results = find(query);
    apply_options(results, opts);
    return results;
}

/* Update */

int Collection::update(const Doc& query, const Doc& data)
{
    int updated = 0;
    for (auto& doc : docs_) {
        if (matches(*doc, query)) {
            merge(*doc, data);
            updated++;
        }
    }
    if (updated > 0) auto_save();
    return updated;
}

bool Collection::update_by_id(int id, const Doc& data)
{
    Doc *doc = get(id);
    if (!doc) return false;
    merge(*doc, data);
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
            it = docs_.erase(it);
            deleted++;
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
    docs_.erase(it);
    auto_save();
    return true;
}

void Collection::clear()
{
    if (docs_.empty()) return;
    docs_.clear();
    auto_save();
}

/* Matching / Merging */

bool Collection::matches(const Doc& doc, const Doc& query)
{
    if (query.fields_.empty()) return true;
    for (const auto& [key, val] : query.fields_) {
        const auto *dv = doc.find_val(key);
        if (!dv) return false;
        if (*dv != val) return false;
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
        !db_->read_only_ && !db_->path_.empty())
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

Database::~Database()
{
    /* Flush pending changes on destruction whatever the auto_save
     * mode (auto_save only controls WHEN saves happen, not the final
     * flush). Read-only and clean dbs are skipped. Failure here is
     * silent by design (dtor must not throw); observe with
     * save()/last_save_ok() in normal flow. */
    if (!path_.empty() && dirty_ && !read_only_)
        save();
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

std::unique_ptr<Database> Database::open(const std::string& path,
                                         const OpenOptions& opts)
{
    auto db = std::unique_ptr<Database>(new Database());
    db->path_ = path;
    db->pretty_ = opts.pretty;
    db->auto_save_ = opts.auto_save;
    db->backup_ = opts.backup;
    db->read_only_ = opts.read_only;
    db->max_file_bytes_ = opts.max_file_bytes > 0
        ? opts.max_file_bytes : DEFAULT_MAX_FILE_BYTES;
    LoadResult r = db->load_from_file();
    if (r == LoadResult::Unusable)
        return nullptr;   /* path cannot be used as a database file */
    db->dirty_ = false;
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
        dirty_ = true;
        if (auto_save_ && batch_depth_ == 0 && !read_only_)
            save();
    }
}

/* Persistence */

bool Database::save()
{
    if (path_.empty()) {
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
    bool ok = write_atomic(path_, json, backup_);
    if (ok) dirty_ = false;
    last_save_ok_ = ok;
    return ok;
}

bool Database::reload()
{
    if (path_.empty()) {
        dirty_ = false;
        return true;
    }
    collections_.clear();
    LoadResult r = load_from_file();
    if (r == LoadResult::Ok) {
        dirty_ = false;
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
        !path_.empty())
        return save();
    return true;
}

Database::LoadResult Database::load_from_file()
{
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
    if (!detail_json_parse(*this, json)) {
        /* invalid file (bad JSON / unsupported version / bad _id):
           predictable state = empty database (documented) */
        collections_.clear();
        return LoadResult::InvalidContent;
    }
    return LoadResult::Ok;
}

} /* namespace utinydb */
