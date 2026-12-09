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
#include <stdexcept>
#include <string_view>
#include <vector>
#include <variant>
#include <memory>
#include <optional>
#include <functional>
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

enum class ValType { Null = 0, Bool, Int, Double, String, Object,
                     Array };

/* Forward declarations needed by Value's recursive alternatives. */
class Doc;
struct ValueArray;

/* Nested values are held through shared pointers so Value can be
 * recursive without an incomplete-type trap: a Doc payload for
 * objects, a ValueArray payload for arrays. */
using Value = std::variant<std::nullptr_t, bool, int64_t, double,
                           std::string, std::shared_ptr<Doc>,
                           std::shared_ptr<ValueArray>>;

/* Deep value equality (python == semantics: numbers compare across
 * int/float, nested structures compare by content, not identity). */
bool value_eq(const Value &a, const Value &b);

/* Array payload — defined once Value exists. */
struct ValueArray {
    std::vector<Value> items;
};

/* Forward declarations */

/* Import modes (python: "merge" | "upsert" | "replace"). */
enum class ImportMode {
    Merge   = 0,   /* skip rows whose _id exists        */
    Upsert  = 1,   /* update existing docs by _id       */
    Replace = 2    /* clear the target first            */
};



class Collection;
class Database;
class Transaction;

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

    /* Nested values — objects & arrays (stored as deep copies). */
    void set_object(const std::string &key, Doc value);
    void set_array(const std::string &key, std::vector<Value> values);
    /* Shared handles to nested payloads; nullptr when the field is
     * missing or of another type. The handle aliases the document —
     * clone the returned Doc if you need isolation. */
    std::shared_ptr<Doc> get_object(const std::string &key) const;
    std::shared_ptr<ValueArray> get_array(
            const std::string &key) const;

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

/* Content codecs (python Compression/EncryptionMiddleware). */
enum class Codec {
    None    = 0,   /* store plain JSON */
    Gzip    = 1,   /* UTDBZ1: + base64(gzip(json)) */
    Encrypt = 2    /* UTDBE1: + base64(nonce||xor) */
};

struct OpenOptions {
    bool      pretty = true;         /* indented JSON output */
    bool      auto_save = true;      /* save after each mutation */
    bool      backup = false;        /* keep path.bak of the previous file */
    bool      read_only = false;     /* refuse all writes to disk */
    bool      auto_migrate = false;  /* walk the registered migration
                                      * chain on open; a bad step makes
                                      * the open itself fail (python
                                      * auto_migrate=True)            */
    bool      file_lock = false;     /* exclusive non-blocking
                                      * <path>.lock held until close
                                      * (python file_lock=True); the
                                      * second opener throws
                                      * StorageError                   */
    Codec     codec = Codec::None;   /* content codec for the file
                                      * (python middlewares=[...])     */
    std::string passphrase;          /* Encrypt codec requires it      */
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

/* Raised when an update would modify the immutable "_id" field. */
class ConstraintError : public std::runtime_error {
public:
    explicit ConstraintError(const std::string &what)
        : std::runtime_error(what) {}
};

/* Duplicate value on a unique index (python UniqueError < ConstraintError). */
class UniqueError : public ConstraintError {
public:
    explicit UniqueError(const std::string &what)
        : ConstraintError(what) {}
};

/* Transaction already finished, or commit failed and the transaction
 * was rolled back (python TransactionError). */
class TransactionError : public std::runtime_error {
public:
    explicit TransactionError(const std::string &what)
        : std::runtime_error(what) {}
};

/* Storage failure: file lock held elsewhere (python StorageError). */
class StorageError : public std::runtime_error {
public:
    explicit StorageError(const std::string &what)
        : std::runtime_error(what) {}
};

/* ============================================================ */
/* Pluggable storage (python StorageBase / JSONStorage /         */
/* CachingMiddleware)                                            */
/* ============================================================ */
/* A storage backend exchanges the serialized JSON *text* with the
 * database: load() returns nullopt when there is no data yet. */
class Storage {
public:
    virtual ~Storage() = default;
    virtual std::optional<std::string> load() = 0;
    virtual bool save(const std::string &json) = 0;
    /* Opaque freshness stamp for the caching wrapper (-1 = never
     * fresh). */
    virtual long long stamp() const { return -1; }
};

/* File backend with atomic writes (python JSONStorage). Codec-free:
 * codecs are configured through OpenOptions on the plain-path open
 * flow. */
class FileStorage : public Storage {
public:
    FileStorage(std::string path, bool backup = false);
    std::optional<std::string> load() override;
    bool save(const std::string &json) override;
    long long stamp() const override;

private:
    std::string path_;
    bool backup_;
};

/* Read cache around an inner backend (python CachingMiddleware);
 * the wrapper does NOT own `inner`. A null inner is unbound — load()
 * then reports failure (python "not bound to a storage"). */
class CachingStorage : public Storage {
public:
    explicit CachingStorage(std::shared_ptr<Storage> inner);
    std::optional<std::string> load() override;
    bool save(const std::string &json) override;
    long long stamp() const override;
    /* Drop the cached copy (python CachingMiddleware.invalidate()). */
    void invalidate();

private:
    std::shared_ptr<Storage> inner_;
    std::optional<std::string> cache_;
    bool has_ = false;
    long long cached_stamp_ = 0;
};

namespace detail {
std::optional<std::string> codecEncode(const std::string &content,
                                       Codec codec,
                                       const std::string &passphrase);
std::optional<std::string> codecDecode(const std::string &content,
                                       Codec codec,
                                       const std::string &passphrase);
}  /* namespace detail */

/* Migration refused: downwards, missing link, bad step, or a
 * callback that failed (python UTinyDBError with the same
 * messages). */
class MigrationError : public std::runtime_error {
public:
    explicit MigrationError(const std::string &what)
        : std::runtime_error(what) {}
};

/* ------------------------------------------------------------
 * Atomic update operations — python operations.py parity.
 * Fields are top-level names for now (dot-path ops land with the
 * paths feature, like the C build).
 * ------------------------------------------------------------ */
struct Op {
    enum class Type {
        Increment, Decrement, Set, Unset, Push, Pull, AddToSet,
        Min, Max, Toggle, CurrentTimestamp, RemoveField, RenameField
    };

    Type        type;
    std::string field;              /* target field (never "_id")   */
    std::string field2;             /* RenameField only: new name   */
    Value       value;              /* Set/Push/... value           */
    double      amount = 0;         /* Increment/Decrement          */

    static Op increment(const std::string &field, double amount);
    static Op decrement(const std::string &field, double amount);
    static Op set(const std::string &field, Value value);
    static Op unset(const std::string &field);
    static Op push(const std::string &field, Value value);
    static Op pull(const std::string &field, Value value);
    static Op addToSet(const std::string &field, Value value);
    static Op min(const std::string &field, Value value);
    static Op max(const std::string &field, Value value);
    static Op toggle(const std::string &field);
    static Op currentTimestamp(const std::string &field);
    static Op removeField(const std::string &field);
    static Op renameField(const std::string &oldName,
                          const std::string &newName);
};

/* Hooks (python HookManager / collection.before|after parity).
 * before(op, fn): fn may mutate the payload in place; for insert and
 * update a returned Doc substitutes it (nullopt = keep as mutated).
 * For 'delete' the return value is discarded (python ignores it) —
 * in-place mutations still apply. after(op, fn): observe only.
 * Throwing from any hook aborts the operation; work already
 * committed earlier in the same call stays committed (python
 * exceptions propagate the same way). */
using DocHook  = std::function<std::optional<Doc>(Doc&)>;
using VoidHook = std::function<void(Doc&)>;
/* before-update hook on the ops path: read-only op list. */
using OpsHook  = std::function<void(const std::vector<Op>&)>;

/* ============================================================
 * Query cache (python QueryCache parity)
 * ============================================================ */

/* Small LRU cache keyed by (collection, condition, options).
 * Enabled with Database::enable_query_cache(); only document
 * conditions are cached (find_all / null condition mirrors
 * python's non-dict condition: never cached). Entries borrow the
 * live Doc* handles find() already returns and are dropped on any
 * mutation of the affected collection — a hit is always exactly
 * what a fresh find would return. Results are deep-copied in
 * python because python find() returns copies; here find() returns
 * live handles by contract, so mutating a hit mutates the stored
 * document (the usual live-handle caveat). */
class QueryCache {
public:
    explicit QueryCache(int max_size = 128);

    bool   enabled = true;
    long   hits()    const { return hits_; }
    long   misses()  const { return misses_; }
    size_t size()    const { return entries_.size(); }

    void invalidate(const std::string& collection);  /* "" = all */
    void clear();

    /* internal (used by Collection::find) */
    bool get(const std::string& coll, const std::string& key,
             std::vector<Doc*>& out);
    void put(const std::string& coll, const std::string& key,
             const std::vector<Doc*>& refs);

private:
    struct Entry {
        std::string key;              /* coll + '\x1f' + cond+opts */
        std::vector<Doc*> refs;       /* borrowed                 */
    };
    int max_size_;
    long hits_ = 0;
    long misses_ = 0;
    std::vector<Entry> entries_;      /* LRU: [0] = oldest        */
};

/* ---- schema + light foreign keys (python schema.py parity) ----
 * Session-level: schemas are NOT persisted in the file format.
 * Spec: users.schema({{"age", ValType::Int},
 *                     {"name", FieldSpec(ValType::String).require()},
 *                     {"plan", FieldSpec(ValType::String)
 *                                  .with_default("free")},
 *                     {"role", FieldSpec().one_of({"admin","user"})}});
 * Rules: required, default (insert only — checked against the type
 * at declaration, python QueryError -> std::invalid_argument),
 * type (bool is NOT accepted for int fields; int IS accepted for
 * double fields), in (allowed list), check (callable). FKs are
 * validated on insert/update only — no cascade ("light FK").
 * ConstraintError on violation. */
struct FieldSpec {
    std::vector<ValType> types;            /* empty = any type    */
    bool                  required = false;
    bool                  has_default = false;
    Value                 default_value = nullptr;
    std::vector<Value>    allowed;         /* empty = no in-list  */
    std::function<bool(const Value&)> check;

    FieldSpec() = default;
    FieldSpec(ValType t) : types{t} {}
    FieldSpec(std::initializer_list<ValType> ts) : types(ts) {}

    FieldSpec &require(bool v = true) { required = v; return *this; }
    FieldSpec &with_default(Value v) {
        default_value = std::move(v); has_default = true;
        return *this;
    }
    FieldSpec &one_of(std::vector<Value> vs) {
        allowed = std::move(vs); return *this;
    }
    FieldSpec &check_fn(std::function<bool(const Value&)> fn) {
        check = std::move(fn); return *this;
    }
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

    /* JSONL — one document per line. to_jsonl: 0 = success,
     * false on I/O or bad args. from_jsonl: rows processed or -1
     * (invalid mode / I/O / invalid line — nothing applied). */
    bool to_jsonl(const std::string& path) const;
    int from_jsonl(const std::string& path,
                   ImportMode mode = ImportMode::Merge,
                   bool preserve_id = true);

    /* Hooks — `op` is python's operation name ('insert', 'update',
     * 'delete', ...). Hooks fire in registration order. */
    void before(const std::string& op, DocHook fn);
    void after(const std::string& op, VoidHook fn);
    /* Ops-payload variant of before('update') (python passes the
     * op list through the same before_update event). */
    void before_update_ops(OpsHook fn);

    /* ---- Aggregates & convenience (feature parity) ---- */

    /* Update the first document matching `query`, or insert `data`
     * when nothing matches. Returns the stored document (internal
     * pointer) or nullptr on bad args. */
    Doc *upsert(const Doc &query, const Doc &data);

    /* Distinct values of `field` over matching docs (first-appearance
     * order, missing fields skipped). Copies — safe to keep. */
    std::vector<Value> distinct(const std::string &field,
                                const Doc *query = nullptr) const;

    /* Options for group_by() — numeric aggregates only; empty field =
     * off. Rows hold the group key under `field` plus "count" and
     * avg_/sum_/min_/max_<field> (int when every value was an int,
     * null for an empty aggregate). */
    struct GroupOpts {
        bool with_count = false;
        std::optional<std::string> avg_field;
        std::optional<std::string> sum_field;
        std::optional<std::string> min_field;
        std::optional<std::string> max_field;
    };

    /* Group matching docs by `field` (first-appearance key order).
     * Each row is a NEW document owned by the caller. */
    std::vector<std::unique_ptr<Doc>> group_by(
            const std::string &field, const Doc *query,
            const GroupOpts &opts) const;
    std::vector<std::unique_ptr<Doc>> group_by(
            const std::string &field,
            const Doc *query = nullptr) const;

    /* Aliases (python-compatible names). */
    std::vector<Doc *> search(const Doc &query);   /* = find()        */
    int truncate();                                /* = clear()       */
    std::vector<Doc> to_list() const;              /* deep copies     */
    std::vector<int64_t> from_list(const std::vector<Doc> &docs);

    /* Update — merges data fields into matching docs; "_id" in `data`
     * is never applied. Returns the number of updated docs. */
    int update(const Doc& query, const Doc& data);
    /* 1 = updated, 0 = no such id (item: statuts bool) */
    bool update_by_id(int id, const Doc& data);

    /* Apply a list of atomic ops to every doc matching query (or to
     * one doc by id). The change is built on a clone first and only
     * then committed in place — a rejected payload never leaves a
     * half-modified document. Throws ConstraintError when any op
     * targets "_id" (checked BEFORE anything is applied). Returns
     * the number of updated docs / whether the id existed. */
    int  update_ops(const Doc &query, const std::vector<Op> &ops);
    bool update_by_id_ops(int id, const std::vector<Op> &ops);

    /* Delete — returns the number of deleted docs. */
    int  remove(const Doc& query);
    bool remove_by_id(int id);
    void clear();

    /* Aggregations (const: they never mutate) */
    int64_t min_int(const std::string& field) const;
    int64_t max_int(const std::string& field) const;
    double  avg(const std::string& field) const;
    int64_t sum_int(const std::string& field) const;

    /* Indexes (python index.py parity) — PERSISTED in
     * _meta.indexes (unlike schemas). Dot paths walk into nested
     * objects (python _resolve). Unique violations throw UniqueError
     * (python UniqueError < ConstraintError). */

    void create_index(const std::vector<std::string> &fields);
    void create_index(const std::string &field) {
        create_index(std::vector<std::string>{field});
    }
    void create_unique_index(const std::vector<std::string> &fields);
    void create_unique_index(const std::string &field) {
        create_unique_index(std::vector<std::string>{field});
    }
    void drop_index(const std::vector<std::string> &fields);
    void drop_index(const std::string &field) {
        drop_index(std::vector<std::string>{field});
    }
    struct IndexInfo {
        std::vector<std::string> fields;
        bool unique;
    };
    std::vector<IndexInfo> indexes() const;

    /* Schema + light foreign keys (python schema.py parity).
     * Re-declaring a field replaces its rule (python dict semantics). */
    Collection &schema(
        const std::vector<std::pair<std::string, FieldSpec>> &spec);
    Collection &foreign_key(const std::string &field,
                            const std::string &ref_collection,
                            const std::string &ref_field = "_id");
    std::vector<std::string> schema_fields() const;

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
    /* Indexes (registry persisted on the Database via _meta) */
    struct IndexEntry {
        std::string key;
        std::vector<Doc *> docs;      /* borrowed live pointers */
    };
    struct Index {
        std::vector<std::string> fields;
        bool unique = false;
        std::vector<IndexEntry> entries;
        void add(Doc &doc);           /* throws UniqueError       */
        void remove(Doc &doc);
        void clear();
        void rebuild(const std::vector<std::unique_ptr<Doc>> &docs);
        std::string key_of(const Doc &doc) const;
        std::string key_from(const Doc &cond) const;  /* condition */
        IndexEntry *find_entry(const std::string &key);
    };
    std::vector<std::unique_ptr<Index>> indexes_;
    void indexes_before_insert_(Doc &doc);   /* throws UniqueError */
    void indexes_after_insert_(Doc &doc);
    void indexes_remove_(Doc &doc);
    void indexes_clear_();
    void indexes_rebuild_();                 /* throws UniqueError */
    /* Index-accelerated find (python _find_raw): true + filled out
     * when an index answers the condition. */
    bool index_lookup_(const Doc &cond, std::vector<Doc *> &out) const;
    std::vector<Doc *> find_indexed_(const Doc &query);

    /* Schema + foreign keys (session-level) */
    struct FieldRule { std::string field; FieldSpec spec; };
    struct FkDef {
        std::string field, ref_collection, ref_field;
    };
    std::vector<FieldRule> schema_rules_;
    std::vector<FkDef>     fks_;
    /* Validate against schema + FKs. inserting=1 applies defaults
     * (python validate_insert); inserting=0 = update rules.
     * Throws ConstraintError. */
    void validate_schema_(Doc &doc, bool inserting) const;

    /* Shared by from_jsonl and Database::import_from: takes over
     * `rows` (python _import_rows). Returns rows processed. */
    int import_rows_(std::vector<std::unique_ptr<Doc>> rows,
                     ImportMode mode, bool preserve_id);

    /* Hook storage + dispatch (python HookManager) */
    std::vector<std::pair<std::string, DocHook>>  before_hooks_;
    std::vector<std::pair<std::string, VoidHook>> after_hooks_;
    std::vector<OpsHook>                          ops_hooks_;
    /* Run every hook for `event`; may mutate `d` in place and return
     * a substitute (caller decides whether to apply it). Throws. */
    std::optional<Doc> run_before(const std::string& event, Doc& d);
    void run_after(const std::string& event, Doc& d);   /* throws */
    void run_before_ops(const std::vector<Op>& ops);    /* throws */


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
    friend class Transaction;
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

    /* Open on a custom storage backend instead of a file (python
     * UTinyDB(storage=backend)). Codecs are file-only: opts.codec
     * != None is rejected (python codec_requires_json_storage). */
    static std::unique_ptr<Database> open(
        std::shared_ptr<Storage> storage,
        const OpenOptions& opts = OpenOptions{});
    static std::unique_ptr<Database> open(const std::string& path,
                                          bool pretty, bool auto_save);
    static std::unique_ptr<Database> open(const std::string& path,
                                          const OpenOptions& opts);
    static std::unique_ptr<Database> memory();

    /* Import another UTinyDB JSON file (python import_from).
     * Incoming _meta is ignored (indexes/version stay local).
     * replace clears every table first; row mode is upsert when mode
     * is Upsert, otherwise merge. true on success. */
    bool import_from(const std::string& path,
                     ImportMode mode = ImportMode::Merge);

    /* ---- Query cache (python parity) ---- */
    /* nullptr until enable_query_cache() is called. */
    QueryCache *query_cache() { return query_cache_.get(); }
    /* Create (max_size >= 1, throws std::invalid_argument) or
     * re-enable the cache; returns it. */
    QueryCache &enable_query_cache(int max_size = 128);
    /* Disable lookups/puts but keep entries and counters. */
    void disable_query_cache();
    /* Drop cached entries for one collection ("" = everything). */
    void invalidate_cache(const std::string& collection);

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

    /* ---- Migrations (python db.migrate / @UTinyDB.migration) ---- */
    /* The instance carries its format version (version(), written as
     * _meta.version on save). Migrations upgrade the LIVE data
     * (collections/documents — the C++ shape of python's fn(data))
     * and bump the version. */
    using MigrateFn = std::function<void(Database &)>;

    /* Current file-format version of this instance (1 for a legacy
     * file without _meta). */
    int version() const { return version_; }

    /* Backing-file size in bytes (0 = in-memory / missing) —
     * python size(). */
    long long size() const;

    /* True when the file changed on disk since this handle last
     * loaded or saved it — python changed_externally(). */
    bool changed_externally() const;

    /* Upgrade to target: with fn = one-shot (fn runs once, version =
     * target); without fn = walk the registered chain. target ==
     * version is a no-op; target < version throws MigrationError. */
    int migrate(int target, MigrateFn fn = nullptr);

    /* Register a chain step from -> to (replaces a step from the
     * same version; must be from < to). Mainly for migrate(target). */
    static void register_migration(int from_v, int to_v, MigrateFn fn);
    /* Drop every registered step (test isolation / reset). */
    static void clear_migrations();

    /* ---- Transactions (python db.transaction() / db.begin()) ---- */
    /* Snapshot semantics: begin() snapshots into a private in-memory
     * shadow; Transaction::collection() handles write to the shadow
     * (main reads keep seeing pre-transaction data). commit() swaps
     * the shadow in and persists with ONE save; a failed write
     * restores the previous state and throws TransactionError.
     * rollback() discards the shadow. Nested begin() joins the
     * outermost transaction. Destroying an unfinished outermost
     * transaction rolls it back. */
    Transaction begin();
    /* Scope helper: fn(tx) — commit on clean exit, rollback + rethrow
     * on exception (python `with db.transaction():`). */
    template <class F>
    void transaction(F &&fn);
    /* 1 while an outermost transaction is active. */
    bool in_transaction() const { return tx_depth_ > 0; }

    bool auto_save_enabled() const { return auto_save_; }
    bool pretty() const { return pretty_; }
    bool is_dirty() const { return dirty_; }
    bool read_only() const { return read_only_; }
    /* Status of the last save()/compact() (auto-save observability). */
    bool last_save_ok() const { return last_save_ok_; }
    const std::string &path() const { return path_; }

    /* Collection access by index (const for the JSON writer,
     * non-const for migration callbacks). */
    const Collection &collection_at(int i) const {
        return *collections_[static_cast<size_t>(i)];
    }
    Collection &collection_at(int i) {
        return *collections_[static_cast<size_t>(i)];
    }

private:
    /* Load-time _meta.indexes registry (consumed by
     * restore_indexes_() at the end of the parse, then cleared). */
    struct MetaIndexSpec {
        std::string collection;
        std::vector<std::string> fields;
        bool unique;
    };
    std::vector<MetaIndexSpec> pending_indexes_;
    void restore_indexes_();          /* throws UniqueError */
    friend bool detail_json_parse(Database &db, const std::string &json);


    Database() = default;

    enum class LoadResult { Ok, InvalidContent, Unusable };

    std::string                              path_;
    std::vector<std::unique_ptr<Collection>> collections_;
    std::unique_ptr<QueryCache> query_cache_;
    bool                                     auto_save_ = true;
    bool                                     pretty_ = true;
    bool                                     backup_ = false;
    bool                                     read_only_ = false;
    bool                                     dirty_ = false;
    int                                      batch_depth_ = 0;
    bool                                     last_save_ok_ = true;
    long long                                max_file_bytes_ = DEFAULT_MAX_FILE_BYTES;
    int                                      tx_depth_ = 0;
    Transaction                             *active_tx_ = nullptr;
    int                                      version_ = FORMAT_VERSION;
    Codec                                    codec_ = Codec::None;
    std::string                              passphrase_;
    std::shared_ptr<Storage>                 storage_;
    int                                      lock_fd_ = -1;   /* <path>.lock */
    bool                                     stamp_valid_ = false;
    long long                                stamp_mtime_ns_ = 0;
    long long                                stamp_size_ = 0;
    void                                     stamp_refresh();

    /* Highest version this process can read: FORMAT_VERSION or the
     * highest registered migration target (python V2DB analogue). */
    static int max_supported_version();

    LoadResult load_from_file();

    friend class Collection;
    friend class Transaction;
    friend bool detail_json_parse(Database &db, const std::string &json);
};

/* ============================================================ */
/* Transaction — snapshot/rollback (python Transaction)          */
/* ============================================================ */

class Transaction {
public:
    Transaction(const Transaction &) = delete;
    Transaction &operator=(const Transaction &) = delete;

    /* Unfinished outermost transaction -> rollback (documented:
     * abandoning a transaction discards it). */
    ~Transaction();

    /* Handle on the transaction snapshot (creates on first use;
     * the main handle's schema/hooks do not apply — python
     * TransactionCollection parity). */
    Collection &collection(const std::string &name);
    Collection &operator[](const std::string &name) {
        return collection(name);
    }

    /* Outermost only: swap + save (throws TransactionError when
     * already finished or the write failed — state restored).
     * Nested commit/rollback are no-op joins. */
    void commit();
    void rollback();

    bool nested() const noexcept { return nested_; }
    bool active() const noexcept { return !committed_ && !rolled_back_; }

private:
    friend class Database;
    explicit Transaction(Database *db);   /* takes the snapshot */

    Database                     *db_ = nullptr;
    std::unique_ptr<Database>     shadow_;   /* outermost only */
    Transaction                  *outer_ = nullptr;
    bool                          nested_ = false;
    bool                          committed_ = false;
    bool                          rolled_back_ = false;
};

template <class F>
void Database::transaction(F &&fn)
{
    Transaction tx = begin();
    try {
        fn(tx);
    } catch (...) {
        if (tx.active()) {
            tx.rollback();
        }
        throw;
    }
    if (tx.active()) {
        tx.commit();                      /* may throw TransactionError */
    }
}

/* Internal JSON functions (separate compilation unit) */
bool        detail_json_parse(Database& db, const std::string& json);
std::string detail_json_write(const Database& db, bool pretty);
/* Compact JSON rendering of one value (used by CSV cells). */
std::string detail_json_value(const Value &v);
/* Parse ONE JSON object (a JSONL line); nullptr on error. */
std::unique_ptr<Doc> detail_json_parse_doc(const std::string& s);
/* Compact JSON rendering of one document (JSONL line). */
std::string detail_json_write_doc(const Doc& d);

} /* namespace utinydb */

#endif /* UTINYDB_HPP */
