/*
 * UTinyDB — Universal TinyDB (C++)
 * Lightweight JSON document database
 *
 * Zero external dependencies — pure C++17 STL.
 *
 * Usage:
 *   #include "utinydb.hpp"
 *
 *   auto db = utinydb::Database::open("data.json");
 *   auto& users = db->collection("users");
 *
 *   utinydb::Doc doc;
 *   doc.set_str("name", "Alice");
 *   doc.set_int("age", 25);
 *   users.insert(doc);
 *
 *   // comparisons + sort/limit
 *   auto adults = users.find_gt("age", 18);
 *   utinydb::FindOptions opts;
 *   opts.sort_by = "age";  opts.limit = 10;
 *   auto top = users.find(utinydb::Doc(), opts);
 *
 * ============================================================
 * Error policy (documented — one clear rule per situation)
 * ============================================================
 * - Programming errors (empty name, "_meta", const access to a missing
 *   collection) throw: std::invalid_argument / std::out_of_range.
 * - open(): returns nullptr ONLY when the path itself is unusable
 *   (not a regular file, unreadable, or bigger than
 *   OpenOptions::max_file_bytes). A file with invalid *content* (bad
 *   JSON, unsupported version, bad _id) loads as an EMPTY database —
 *   best-effort, documented, predictable.
 * - save() / reload() / export_to() / compact() / end_batch(): return
 *   bool, never throw (I/O errors, disk full, permission denied, or
 *   read-only refusal -> false).
 * - auto-save failures are silent by design (the destructor cannot
 *   throw); call save() explicitly and check last_save_ok() when it
 *   matters.
 *
 * ============================================================
 * Concurrency
 * ============================================================
 * Single-threaded: no internal locking. Do not use one Database from
 * several threads at once. Multi-process access is NOT supported (last
 * writer wins); saves are atomic (tmp + fsync + rename), so a reader
 * always sees a complete old or new file, never a torn one.
 *
 * ============================================================
 * Ownership / mutation semantics
 * ============================================================
 * - insert() clones the document; the caller keeps its own copy.
 * - On a non-const Collection, find()/find_all()/get() return mutable
 *   Doc* — writing through them BYPASSES update() validation and
 *   auto-save (documented escape hatch). Prefer the const overloads
 *   (const Doc*) or update().
 * - Returned pointers are invalidated by remove()/clear()/reload()/
 *   drop() (the usual container-invalidation rules).
 * - get_str()/try_get_str() point INTO the document: the pointer /
 *   string_view is invalidated by any mutation of that document.
 * - _id is immutable: set_*("_id", ...) on a document that already has
 *   an id is ignored, insert() ignores a user-supplied "_id", and
 *   update() never applies an "_id" field.
 */

#ifndef UTINYDB_HPP
#define UTINYDB_HPP

#include <string>
#include <string_view>
#include <vector>
#include <variant>
#include <memory>
#include <optional>
#include <cstdint>

namespace utinydb {
/* File format version written/understood by this build.
 * Files with a newer "_meta.version" are rejected at load. */
constexpr int FORMAT_VERSION = 1;

/* Default guard for load(): refuse files bigger than this unless
 * OpenOptions::max_file_bytes says otherwise. */
constexpr long long DEFAULT_MAX_FILE_BYTES = 268435456LL;  /* 256 MiB */

/* ============================================================
 * Value types
 * ============================================================ */

enum class ValType { Null = 0, Bool, Int, Double, String };

using Value = std::variant<std::nullptr_t, bool, int64_t, double, std::string>;

/* Forward declarations */
class Collection;
class Database;

/* Collection name rules: non-empty, <= 64 chars, first char [A-Za-z_],
 * rest [A-Za-z0-9_-]; "_meta" is reserved for the file format. */
bool valid_collection_name(const std::string& name) noexcept;

/* ============================================================
 * Doc — Document (key-value pairs)
 * ============================================================ */

class Doc {
public:
    Doc() = default;

    /* Setters — writes to "_id" on a document that already has an id
     * are IGNORED (the id is immutable; see header policy). */
    void set_str(const std::string& key, const std::string& val);
    void set_int(const std::string& key, int64_t val);
    void set_dbl(const std::string& key, double val);
    void set_bool(const std::string& key, bool val);
    void set_null(const std::string& key);

    /* Getters (return default if missing: nullptr/0/0.0/false) */
    const char *get_str(const std::string& key) const;
    int64_t     get_int(const std::string& key) const;
    double      get_dbl(const std::string& key) const;
    bool        get_bool(const std::string& key) const;
    ValType     get_type(const std::string& key) const;

    /* Strict getters: present AND exactly that type (item: try_get).
     * try_get_str returns a view INTO the document — invalidated by any
     * subsequent mutation of this Doc. */
    std::optional<std::string_view> try_get_str(const std::string& key) const;
    std::optional<int64_t>          try_get_int(const std::string& key) const;
    std::optional<double>           try_get_dbl(const std::string& key) const;
    std::optional<bool>             try_get_bool(const std::string& key) const;

    /* Utilities */
    bool has(const std::string& key) const;
    int  id() const { return id_; }
    int  field_count() const { return static_cast<int>(fields_.size()); }
    /* Removing "_id" from a document that has an id is ignored. */
    void remove_field(const std::string& key);
    Doc  clone() const;

    /* Field access (for JSON serialization) */
    const std::vector<std::pair<std::string, Value>> &fields() const {
        return fields_;
    }

    /* Sync _id member from "_id" field (used by JSON parser) */
    void sync_id_from_field() {
        if (has("_id")) id_ = static_cast<int>(get_int("_id"));
    }

private:
    std::vector<std::pair<std::string, Value>> fields_;
    int id_ = -1;

    Value       *find_val(const std::string& key);
    const Value *find_val(const std::string& key) const;
    void         set_value(const std::string& key, Value val);

    friend class Collection;
};

/* ============================================================
 * Query options — sort / limit / offset (item: tri et limite)
 * ============================================================ */

struct FindOptions {
    int         limit = -1;      /* < 0 = unlimited */
    int         offset = 0;      /* rows to skip after matching/sorting */
    std::string sort_by;         /* empty = keep insertion order */
    bool        sort_desc = false;
};

/* ============================================================
 * Open options (item: backup, read-only, limits)
 * ============================================================ */

struct OpenOptions {
    bool      pretty = true;         /* indented JSON output */
    bool      auto_save = true;      /* save after each mutation */
    bool      backup = false;        /* keep path.bak of the previous file */
    bool      read_only = false;     /* refuse all writes to disk */
    long long max_file_bytes = DEFAULT_MAX_FILE_BYTES;  /* load guard */
};

/* ============================================================
 * Collection — Named collection of documents
 * ============================================================ */

/* CSV options — RFC 4180 import/export (utdb-csv spec v1).
 * Writing: UTF-8, CRLF endings, minimal quoting, optional header,
 * columns = union of fields with _id first. Reading: CR/LF/CRLF, BOM
 * ignored, blank lines skipped, quoted cells preserved verbatim.
 * infer_types: unquoted empty -> null, true/false -> bool, integer
 * without leading zeros -> int, fraction/exponent -> float, else
 * string; a QUOTED field is always a string ("007", "", "30").
 * escape_formulas prefixes ' on strings starting with = + - @ tab CR
 * LF (OWASP ASVS V1.2.10; numbers untouched).
 * Import is atomic (any structural error leaves the collection
 * unchanged and returns -1) and preserves valid unique _id values. */
struct CsvOptions {
    std::string delimiter = ",";   /* first byte used; empty = ','     */
    bool header        = true;     /* write / require a header row    */
    bool infer_types   = true;     /* infer bool/int/float on import  */
    bool escape_formulas = false;  /* prefix ' on dangerous strings    */
    bool bom           = false;    /* write a UTF-8 BOM (export only)  */
};

class Collection {
public:
    /* Insert — doc is cloned internally; a user "_id" is ignored.
     * Returns the stored copy (reference valid until removal). */
    Doc &insert(const Doc& doc);
    /* Insert many with ONE save at the end (not per document).
     * Returns the ids created, in order. */
    std::vector<int64_t> insert_many(const std::vector<Doc>& docs);

    /* Find — mutable handles (see header: bypass update()/auto-save) */
    Doc              *get(int id);
    Doc              *find_one(const Doc& query);
    std::vector<Doc*> find(const Doc& query);
    std::vector<Doc*> find_all();
    bool              exists(const Doc& query);

    /* Find — const handles (preferred for read-only code) */
    const Doc              *get(int id) const;
    const Doc              *find_one(const Doc& query) const;
    std::vector<const Doc*> find(const Doc& query) const;
    std::vector<const Doc*> find_all() const;
    bool                     exists(const Doc& query) const;

    /* id lookup without a Doc (item: exists_id) */
    bool exists_id(int id) const;

    /* Simple comparisons (item: comparateurs) — numeric ops match Int
     * and Double fields (cross-type), never throw; type mismatch and
     * missing field simply do not match. */
    std::vector<Doc*> find_gt(const std::string& field, double bound);
    std::vector<Doc*> find_gte(const std::string& field, double bound);
    std::vector<Doc*> find_lt(const std::string& field, double bound);
    std::vector<Doc*> find_lte(const std::string& field, double bound);
    std::vector<Doc*> find_contains(const std::string& field,
                                    const std::string& substr);
    std::vector<Doc*> find_has(const std::string& field);
    std::vector<const Doc*> find_gt(const std::string& field, double bound) const;
    std::vector<const Doc*> find_gte(const std::string& field, double bound) const;
    std::vector<const Doc*> find_lt(const std::string& field, double bound) const;
    std::vector<const Doc*> find_lte(const std::string& field, double bound) const;
    std::vector<const Doc*> find_contains(const std::string& field,
                                          const std::string& substr) const;
    std::vector<const Doc*> find_has(const std::string& field) const;

    /* find with sort / limit / offset (item: tri et limite).
     * Sort is a total order (missing < bool < numbers < string) with an
     * _id tiebreak — deterministic across runs. */
    std::vector<Doc*>       find(const Doc& query, const FindOptions& opts);
    std::vector<const Doc*> find(const Doc& query, const FindOptions& opts) const;

    int count() const { return static_cast<int>(docs_.size()); }

    /* CSV (RFC 4180) — src/utinydb_csv.cpp */
    std::string to_csv(const CsvOptions& opts = CsvOptions{}) const;
    /* 1 = success, 0 = failure (bad args / I/O). */
    bool export_csv(const std::string& path,
                    const CsvOptions& opts = CsvOptions{}) const;
    /* Rows imported (>= 0) or -1 on a structural error (atomic). */
    int from_csv(const std::string& text,
                 const CsvOptions& opts = CsvOptions{});
    /* Same, reading a file; -1 on I/O or structural error. */
    int import_csv(const std::string& path,
                   const CsvOptions& opts = CsvOptions{});

    /* Update — merges data fields into matching docs; "_id" in `data`
     * is never applied. Returns the number of updated docs. */
    int update(const Doc& query, const Doc& data);
    /* 1 = updated, 0 = no such id (item: statuts bool) */
    bool update_by_id(int id, const Doc& data);

    /* Delete — returns the number of deleted docs. */
    int  remove(const Doc& query);
    bool remove_by_id(int id);
    void clear();

    /* Aggregations (const: they never mutate) */
    int64_t min_int(const std::string& field) const;
    int64_t max_int(const std::string& field) const;
    double  avg(const std::string& field) const;
    int64_t sum_int(const std::string& field) const;

    const std::string &name() const { return name_; }

    /* Next auto-increment id (used by the JSON parser to repair missing _id) */
    int peek_next_id() const { return next_id_; }

    /* Add a pre-built doc directly, preserving its _id (used by JSON parser) */
    void add_doc_raw(std::unique_ptr<Doc> doc) {
        if (doc->id() >= next_id_) next_id_ = doc->id() + 1;
        docs_.push_back(std::move(doc));
    }

    /* Read-only doc access (for JSON writer) */
    int doc_count() const { return static_cast<int>(docs_.size()); }
    const Doc &doc_at(int i) const { return *docs_[static_cast<size_t>(i)]; }

private:
    Collection(const std::string& name, Database* db);

    std::string                       name_;
    std::vector<std::unique_ptr<Doc>> docs_;
    int                               next_id_ = 1;
    Database                         *db_;

    static bool matches(const Doc& doc, const Doc& query);
    static void merge(Doc& target, const Doc& data);
    void auto_save();

    template <class Pred>
    std::vector<Doc*> collect(Pred pred) {
        std::vector<Doc*> out;
        for (auto& d : docs_)
            if (pred(*d)) out.push_back(d.get());
        return out;
    }
    template <class Pred>
    std::vector<const Doc*> collect(Pred pred) const {
        std::vector<const Doc*> out;
        for (auto& d : docs_)
            if (pred(*d)) out.push_back(d.get());
        return out;
    }

    friend class Database;
};

/* ============================================================
 * Database — Main database
 * ============================================================ */

class Database {
public:
    ~Database();

    /* Factory methods.
     * open(): nullptr only when the PATH is unusable; invalid content
     * loads as an empty database (see header error policy). */
    static std::unique_ptr<Database> open(const std::string& path);
    static std::unique_ptr<Database> open(const std::string& path,
                                          bool pretty, bool auto_save);
    static std::unique_ptr<Database> open(const std::string& path,
                                          const OpenOptions& opts);
    static std::unique_ptr<Database> memory();

    /* Non-copyable, non-movable (pointer stability for back-refs) */
    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;
    Database(Database&&) = delete;
    Database& operator=(Database&&) = delete;

    /* Collection access — non-const CREATES on first use (throws
     * std::invalid_argument for empty / "_meta" / invalid charset). */
    Collection &collection(const std::string& name);
    /* Const access — never creates; throws std::out_of_range if the
     * collection does not exist. */
    const Collection &collection(const std::string& name) const;
    /* No-throw lookup, never creates (nullptr if absent). */
    Collection       *find_collection(const std::string& name) noexcept;
    const Collection *find_collection(const std::string& name) const noexcept;

    void drop(const std::string& name);
    int  collection_count() const {
        return static_cast<int>(collections_.size());
    }

    /* Persistence — bool status, never throw (see header policy) */
    bool save();
    bool reload();
    bool export_to(const std::string& path);
    /* Rewrite the file in canonical compact form (and, on success, drop
     * the dirty flag). No-op true for in-memory databases. */
    bool compact();

    /* Batch mode: suppress auto-save until the outermost end_batch(),
     * which saves once if dirty. Nesting is counted. */
    void begin_batch();
    bool end_batch();

    bool auto_save_enabled() const { return auto_save_; }
    bool pretty() const { return pretty_; }
    bool is_dirty() const { return dirty_; }
    bool read_only() const { return read_only_; }
    /* Status of the last save()/compact() (auto-save observability). */
    bool last_save_ok() const { return last_save_ok_; }
    const std::string &path() const { return path_; }

    /* Read-only collection access (for JSON writer) */
    const Collection &collection_at(int i) const {
        return *collections_[static_cast<size_t>(i)];
    }

private:
    Database() = default;

    enum class LoadResult { Ok, InvalidContent, Unusable };

    std::string                              path_;
    std::vector<std::unique_ptr<Collection>> collections_;
    bool                                     auto_save_ = true;
    bool                                     pretty_ = true;
    bool                                     backup_ = false;
    bool                                     read_only_ = false;
    bool                                     dirty_ = false;
    int                                      batch_depth_ = 0;
    bool                                     last_save_ok_ = true;
    long long                                max_file_bytes_ = DEFAULT_MAX_FILE_BYTES;

    LoadResult load_from_file();

    friend class Collection;
};

/* Internal JSON functions (separate compilation unit) */
bool        detail_json_parse(Database& db, const std::string& json);
std::string detail_json_write(const Database& db, bool pretty);

} /* namespace utinydb */

#endif /* UTINYDB_HPP */
