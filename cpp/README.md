# UTinyDB (C++)

Lightweight JSON document database in C++17. Single external dependency.
Same file format and API vocabulary as the [Python](../python/),
[C](../c/), [Java](../java/) and [PHP](../php/) builds.

```bash
make test           # build + run the test suite (139 tests)
make test-asan      # AddressSanitizer + UBSan
make test-valgrind  # memory leak check
make demo           # runnable tour of the API
make bench          # micro-benchmark (1k/10k docs)
```

Documentation style: **Doxygen blocks in the public header**
(`include/utinydb.hpp` — brief summary first, then `@param` / `@return`
/ `@throws`, the convention of Abseil and fmt: the header *is* the
reference). This README is the narrative reference: error policy,
ownership rules and per-feature guides.

## Contents

1. [Dependencies](#dependencies) · [Quick start](#quick-start)
2. [API](#api)
   - [Database](#database) · [Error policy](#error-policy-one-rule-per-situation)
   - [Collections](#collections) · [Documents](#documents-doc) · [CRUD](#crud)
   - [Aggregations](#aggregations) · [Indexes](#indexes)
   - [Schema + foreign keys](#schema--foreign-keys) · [Hooks](#hooks-beforeafter)
   - [Query cache](#query-cache) · [Atomic operations](#atomic-operations)
   - [Transactions](#transactions) · [Migrations](#migrations) · [Storage & codecs](#storage--codecs)
3. [File format & `_id` policy](#file-format--id-policy) · [Concurrency](#concurrency)
4. [CSV](#csv-rfc-4180) · [JSONL](#json-lines-jsonl) · [Build](#build) · [Benchmarks](#benchmarks)
5. [Limits](#limits--what-this-is-not-for) · [Architecture](#architecture) · [Licence](#licence)

## Dependencies

- [Prism](https://github.com/Ulib-opensource/prism) — Universal print for C++ (header-only)

## Quick Start

```cpp
#include "utinydb.hpp"
#include <prism/prism.hpp>

using namespace utinydb;
using namespace prism;

int main()
{
    auto db = Database::open("data.json");   // nullptr = unusable path
    auto& users = db->collection("users");

    // Insert
    Doc doc;
    doc.set_str("name", "Alice");
    doc.set_int("age", 25);
    doc.set_str("role", "admin");
    users.insert(doc);

    // Find by field
    Doc q;
    q.set_str("role", "admin");
    for (auto* user : users.find(q)) {
        println("{} (age {})",
                user->get_str("name"),
                user->get_int("age"));
    }

    return 0;
}
```

The JSON file is human-readable and versioned (identical across the
five implementations):

```json
{
  "_meta": { "version": 1,
             "indexes": { "users": [
               {"fields": ["email"], "unique": true} ] } },
  "users": [
    {"_id": 1, "name": "Alice", "age": 25, "role": "admin"}
  ]
}
```

## API

### Database

```cpp
auto db = Database::open("data.json");              // Open/create file
auto db = Database::open(path, pretty, auto_save);   // With options
auto db = Database::open(path, opts);                // OpenOptions (see below)
auto db = Database::memory();                         // In-memory only
// ~Database() flushes pending changes and frees automatically (RAII)
db->save();            // -> bool, never throws
db->reload();          // -> bool, never throws
db->export_to("backup.json");  // -> bool
db->compact();         // -> bool, rewrite file in canonical compact form
db->begin_batch();     // defer auto-save...
db->end_batch();       // ...and flush once at the end -> bool
db->last_save_ok();    // status of the last save/compact attempt
```

```cpp
OpenOptions opts;
opts.pretty         = true;    // indented output
opts.auto_save      = true;    // save after each mutation
opts.backup         = false;   // keep <file>.bak of the previous version
opts.read_only      = false;   // refuse all disk writes (save() -> false)
opts.max_file_bytes = 256 << 20;  // load guard (default 256 MiB)
auto db = Database::open("data.json", opts);
```

### Error policy (one rule per situation)

| Situation | Behaviour |
|---|---|
| Empty / `_meta` / invalid-charset collection name | throws `std::invalid_argument` |
| `const collection()` on a missing name | throws `std::out_of_range` |
| `open()` — path unusable (directory, missing parent dir, unreadable, bigger than `max_file_bytes`) | returns `nullptr` |
| `open()` — file with invalid **content** (bad JSON / bad version / bad `_id` / unique-index violation at restore) | loads as an **empty** database (best-effort, documented) |
| `save()` / `reload()` / `export_to()` / `compact()` / `end_batch()` | `bool`, never throw (I/O error, disk full, permission denied, read-only refusal → `false`) |
| auto-save failure (incl. destructor) | silent by design; check `save()` / `last_save_ok()` in normal flow |
| Schema / FK violation on insert or update | throws `ConstraintError` |
| Duplicate value on a unique index | throws `UniqueError` (derives from `ConstraintError`) |

```cpp
try {
    users.create_unique_index("email");
} catch (const UniqueError& e) {          // IS-A ConstraintError
    // "Unique constraint failed on field 'email': value already exists"
} catch (const ConstraintError& e) {      // schema / FK too
    ...
}
```

### Collections

```cpp
auto& users = db->collection("users");   // non-const: CREATES on first use
const auto& users = db->collection("users");  // const: never creates,
                                              // throws std::out_of_range if absent
db->find_collection("users");            // -> Collection* (nullptr, never throws)
db->drop("users");
db->collection_count();
```

**Collection names** must match `[A-Za-z_][A-Za-z0-9_-]{0,63}` — anything
else (empty, spaces, quotes, digits first, > 64 chars) makes `collection()`
throw `std::invalid_argument`; the JSON parser rejects them as a parse
error instead of throwing. `_meta` is reserved for the file format.

### Documents (Doc)

```cpp
Doc doc;

// Setters
doc.set_str("name", "Alice");
doc.set_int("age", 25);
doc.set_dbl("score", 95.5);
doc.set_bool("active", true);
doc.set_null("email");
doc.set_object("address", nested);       // takes a Doc by value
doc.set_array("tags", {Value("a"), Value(1)});

// Getters (return default if missing)
const char* name = doc.get_str("name");  // nullptr if missing
int64_t age      = doc.get_int("age");   // 0 if missing
double score     = doc.get_dbl("score"); // 0.0 if missing
bool active      = doc.get_bool("active");

// Strict getters (std::optional — no silent defaults)
doc.try_get_str("name");  // std::optional<std::string_view> (view INTO the doc:
                          // invalidated by any later mutation of this Doc)
doc.try_get_int("age");   // std::optional<int64_t>  — wrong type or missing
doc.try_get_dbl("score"); // std::optional<double>   //   -> std::nullopt
doc.try_get_bool("active");

// Utilities
doc.has("name");         // true or false
doc.id();                // _id value (immutable once assigned)
doc.field_count();
doc.remove_field("key"); // ignored for "_id" on documents with a real id
Doc copy = doc.clone();
```

`_id` is immutable: `set_*("_id", ...)` on a document that already carries
an id is ignored, `insert()` ignores a user-supplied `_id`, and `update()`
never applies an `_id` field.

### CRUD

```cpp
// Insert (doc is cloned internally; one save for the whole call)
Doc& inserted = col.insert(doc);
std::vector<int64_t> ids = col.insert_many(docs_vector);

// Find (const overloads exist and return const Doc* — preferred for reads)
Doc* doc = col.get(id);                  // By _id
Doc* doc = col.find_one(query);          // First match
auto results = col.find(query);          // All matches (vector<Doc*>)
auto all     = col.find_all();           // All docs
col.count();
col.exists(query);
col.exists_id(id);

// Simple comparisons — never throw; missing field / wrong type = no match
col.find_gt("age", 18);      // Int AND Double fields compare numerically
col.find_gte("age", 18);
col.find_lt("age", 65);
col.find_lte("age", 65);
col.find_contains("name", "ali");   // substring
col.find_has("email");               // field present (any type)

// find with sort / limit / offset (deterministic total order + _id tiebreak)
FindOptions opts;
opts.sort_by   = "age";   // empty = insertion order
opts.sort_desc = false;
opts.limit     = 10;      // < 0 = unlimited
opts.offset    = 0;
auto page = col.find(query, opts);

// Update (merges data into matching docs; "_id" in data is never applied)
int n  = col.update(query, data);        // number of updated docs
bool ok = col.update_by_id(id, data);    // false if no such id

// Delete
int  n  = col.remove(query);             // number of deleted docs
bool ok = col.remove_by_id(id);          // false if no such id
col.clear();
```

**Mutation & result handles (ownership):** `find()` on a **non-const**
collection returns mutable `Doc*` — writing through them bypasses
`update()` (no merge policy) and auto-save. Prefer the `const` overloads
(`const Doc*`) for reads and `update()` for writes. Returned pointers are
invalidated by `remove()` / `clear()` / `reload()` / `drop()`; on a given
document, `get_str()` / `try_get_str()` views are invalidated by any
mutation of that document.

### Aggregations

```cpp
col.min_int("age");
col.max_int("age");
col.avg("age");
col.sum_int("score");
col.distinct("role");                 // + optional condition
col.group_by("dept", opts);           // count / avg / sum / min / max
```

Missing and non-numeric values are skipped; empty collection → `0` / `0.0`.

### Indexes

Per-collection field indexes (python `index.py` parity), **persisted in
`_meta.indexes`** and rebuilt eagerly at open.

```cpp
users.create_index("email");                    // single field
users.create_unique_index("email");             // unique
users.create_index(std::vector<std::string>{"city", "age"});  // composite
users.create_index("counters.views");           // dot path into objects

auto infos = users.indexes();                   // vector<IndexInfo>
// infos[i].fields, infos[i].unique
users.drop_index("email");                      // unknown = no-op

Doc q; q.set_str("email", "a@x");
users.find(q);                                   // accelerated automatically
```

Semantics (identical in Python / C):

* **Key** = canonical tuple of the field values **in declaration order**;
  dot paths walk into nested objects; a missing field is a distinct
  sentinel (never equal to null). Numbers are canonical (`5` ≡ `5.0`).
* **Unique**: a second document with the same key throws `UniqueError`
  — checked **before** the document is stored, so a failed insert never
  mutates the collection. Creating a unique index over data that already
  violates it throws `ConstraintError` and the index is **not stored**.
* Maintenance: insert checks unique first then appends; update rebuilds
  after commit; remove deletes the old key; `clear()` resets the whole
  registry (python parity).
* On open, `_meta.indexes` is restored and every index rebuilt; a
  violation makes the file invalid content → empty database (documented
  C++ policy, same as bad JSON).
* `find()` / `find_one()` accelerate equality lookups on a declared
  single field or a composite fully covered by the condition (declared
  order or same set); otherwise a normal scan runs — results are
  identical.

### Schema + foreign keys

Optional per-collection validation (python `schema.py` parity), off
by default.

```cpp
users.schema({{"age", ValType::Int},
              {"name", FieldSpec(ValType::String).require()},
              {"plan", FieldSpec(ValType::String).with_default("free")},
              {"role", FieldSpec().one_of({"admin", "user"})},
              {"score", FieldSpec({ValType::Int, ValType::Double})}});
users.schema({{"age", FieldSpec(ValType::Int)
                      .check_fn([](const Value &v) { ... })}});
players.foreign_key("team", "teams", "code");   // "_id" default
auto fields = users.schema_fields();
```

Rules (python `FieldRule`):

- `required` — missing/None value rejected on insert (default false).
- `default` — applied **on insert only** (never back-fills on
  update) and checked against the type at declaration.
- type — `bool` is **not** accepted for `int` fields; `int` **is**
  accepted for `float`/`double` fields (documented strictness).
- `in` — value must be one of the listed values.
- `check` — arbitrary predicate/callable, must return true.

Foreign keys are validated on **insert/update only** — no cascade, no
referential repair on delete ("light FK"): a value must exist in
`ref_collection.ref_field` (default `_id`); None/absent is allowed.

Schemas are **session-level**: they are not persisted in the file
format (reopening a database requires re-declaring them).

Violations throw `ConstraintError` (`UniqueError` for unique indexes).

### Hooks (before/after)

Per-collection middleware (`HookManager` python parity): callbacks
fire in registration order around `insert`, `update` and `remove`.

```cpp
users.before("insert", [](Doc& d) -> std::optional<Doc> {
    d.set_str("status", "active");
    return std::nullopt;         // or a Doc to substitute it
});
users.after("insert", [](Doc& d) { /* observe */ });
users.before_update_ops([](const std::vector<Op>& ops) { /* ... */ });
```

- `before("delete")` return value is discarded (python ignores it
  too) — in-place mutations still apply. `after_*` observe only.
- **Throwing from a hook aborts the operation**; work already
  committed earlier in the same call stays committed (python
  exceptions propagate the same way).
- The ops path (`update_ops`) runs `before_update_ops` (read-only
  list) plus `after_update` per document.
- `clear()` does not fire delete hooks (python's `clear()` either).

### Query cache

Optional LRU result cache (`QueryCache` python parity), off by
default.

```cpp
QueryCache &cache = db->enable_query_cache(128);  // < 1 throws
long h = cache.hits(), m = cache.misses();
size_t n = cache.size();
db->disable_query_cache();          // keeps entries + counters
cache.clear();
db->invalidate_cache("users");      // "" = everything
```

`find(query)` and `find(query, FindOptions)` are cached;
`find_all()` is not.

- Only **document conditions** are cached; the fluent builder path is
  never cached (python's fluent `Query` has no stable key).
- Key = (collection, condition, options): any `FindOptions` change
  (sort/limit/offset) is a separate entry.
- LRU eviction beyond `max_size` (>= 1, else error); `disable`
  keeps entries **and** hit/miss counters (python parity).
- Entries **borrow the live handles** `find()` already returns and
  are invalidated by every mutation of the affected collection —
  a hit is always exactly what a fresh find would return.

### Atomic operations

MongoDB-style update operators (`ops.*` python parity), applied in
order; validation runs before anything is committed:

```cpp
std::vector<Op> ops = {
    Op::set("role", Value("admin")),
    Op::unset("temp"),
    Op::increment("score", Value(10)),
    Op::push("tags", Value("vip")),
    Op::rename_field("name", "full_name"),
};
int n = col.update_ops(query, ops);            // dot paths work
bool ok = col.update_by_id_ops(id, ops);
```

Available: `set`, `unset`, `increment`, `decrement`, `push`, `pull`,
`addToSet`, `min`, `max`, `toggle`, `currentTimestamp`, `removeField`,
`renameField` (13, one per language).

### Transactions

Snapshot semantics (python `db.transaction()`): `db->begin()` shadows the
live collections, `transaction<F>(fn)` runs a block under that shadow and
commits on success / rolls back on throw, `in_transaction()` reports the
state. A failed save rolls back automatically and throws
`TransactionError`.

```cpp
db->begin();
Collection &users = db->collection("users");   // shadowed
/* ... mutations ... */
db->transaction([&](Database &tx) { /* nested = no-op join */ });
// commit / rollback of the outermost only
```

* Nested begins are a **no-op join**; double finish throws
  `TransactionError("transaction already finished")`.
* Destroying the handle with an unfinished outermost transaction
  **rolls back** automatically.
* Thread-safe builds: the shadow swap rebinds `db_` (UAF-free).

### Migrations

The live file-format version is `db->version()` (writer emits it, parser
validates it, legacy files = 1). Registered migrations are process-global:

```cpp
Database::register_migration(1, 2, [](Database &d) { /* ... */ });
int v = db->migrate(2);          // one-shot (fn runs once)
int v2 = db->migrate(3);         // chain walk when fn == nullptr
```

* Errors: downwards / missing link / bad step throw `MigrationError`
  (python messages preserved).
* `Database::clear_migrations()`; `Database::max_supported_version()` =
  `max(FORMAT_VERSION, registry to)` (python V2DB analogue).
* `OpenOptions::auto_migrate` walks the chain at open; a bad step makes
  the open return `nullptr` — python `auto_migrate=True`.

### Storage & codecs

* **File lock** — `OpenOptions::file_lock`: exclusive non-blocking
  `<path>.lock` held until the handle dies (python `file_lock=True`);
  a second opener throws `StorageError`.
* **Observability** — `db->size()` (backing-file bytes) and
  `db->changed_externally()` (freshness stamp refreshed on load/save/
  reload) — python `size()` / `changed_externally()`.
* **Codecs** — `OpenOptions::codec` + `passphrase`: `Codec::Gzip`
  (`UTDBZ1:` + base64(gzip)) or `Codec::Encrypt` (`UTDBE1:` +
  base64(nonce16 ∥ SHA-256-keystream XOR)) — byte-compatible with
  python. Plain files load with a codec configured; codecs are
  file-only (rejected with a custom storage).
* **Pluggable storage** — abstract `Storage` (`load`/`save`/`stamp`),
  `Database::open(shared_ptr<Storage>, opts)`; built-ins `FileStorage`
  (atomic writes = python `JSONStorage`) and `CachingStorage`
  (write-through cache = python `CachingMiddleware`) with
  `invalidate()`.

## File format & `_id` policy

See [`python/README.md`](../python/README.md) — the format is identical
across implementations:

* `_meta.version` > `FORMAT_VERSION` → the database loads as empty.
* `_meta.indexes` is restored at open (indexes rebuilt, violations →
  empty database).
* Documents with a missing `_id` are repaired (auto-assigned); duplicate or
  non-positive `_id` → empty database (documented best-effort parsing).
* `insert()` ignores a user-supplied `_id`; `update()` merges fields but can
  never change `_id`.
* Writes are atomic: `tmp` → `fsync` → `rename`. Optional `<file>.bak`
  (`OpenOptions.backup`) keeps the previous version.

## Concurrency

Single-threaded: no internal locking, unlike a thread-safe wrapper.
Concurrent access from several threads or processes can corrupt data —
serialize access yourself (saves are atomic: a reader sees the old or the
new file, never a torn one).

## Build

> The gzip codec links **zlib** (`-lz`, auto-detected by the
> Makefile — override with `make ZLIB_LIBS=...`). Encryption and
> everything else are dependency-free.

```bash
make test           # Build + run tests (139 tests)
make test-asan      # AddressSanitizer + UBSan
make test-valgrind  # Memory leak check
make demo           # Build and run example
make clean
```

Adjust the Prism dependency path in the Makefile (`PRISM_INC`) to match
your setup.

## Benchmarks

```bash
make bench           # build + run examples/bench.cpp (release flags)
```

Illustrative numbers on one machine (10 000 docs, release build) — your
mileage will vary:

| Operation | Throughput |
|---|---|
| `insert` (auto-save off) | ~580 k docs/s |
| `insert_many` (one save) | ~1.3 M docs/s |
| `find` (match on field) | ~0.9 ms/query |
| `save` (atomic, 10 k docs) | ~9 ms |
| `reload` (10 k docs) | ~0.8 s |

## Limits — what this is NOT for

- **Not for large volumes**: everything is held in RAM as C++ objects and
  the whole file is re-read on load / re-written on save. A few MB of JSON
  (tens of thousands of documents) is the intended envelope; for anything
  bigger use SQLite/DuckDB.
- **Not multi-process**: several processes on the same file means
  last-writer-wins races. One process, one `Database`.
- **Not ACID (durable)**: atomic saves protect against *torn files*
  (crash mid-write) and F7 snapshot transactions give single-process
  commit/rollback (see [Transactions](#transactions)), but there is no
  WAL/replication — not a system of record.
- **Single-threaded**: no internal locks (see Concurrency).
- **Intended for**: configuration stores, small tools, caches, prototypes,
  embedded/edge scripts — not a system of record.

## CSV (RFC 4180)

RFC 4180 import/export (`utdb-csv` spec v1 — identical in all five
builds; shared binary fixtures in `../c/tests/fixtures/*.csv`).

```cpp
CsvOptions o;
o.delimiter = ";"; o.escape_formulas = true; o.bom = true;

std::string text = users.to_csv(o);
users.export_csv("users.csv", o);          // bool, false on I/O error
int n = users.from_csv(text, o);           // >= 0 rows, -1 = error (atomic)
int m = users.import_csv("users.csv", o);
```

**Guarantees** — UTF-8, CRLF endings, minimal quoting, optional header,
columns = union of fields with `_id` first, spaces are data. Reading
accepts CR/LF/CRLF, skips blank lines, ignores the UTF-8 BOM and keeps
the last record without terminator. **A quoted field is always a
string** (`"007"`, `""`, `"30"`); inference maps empty → null,
`true/false` → bool, integer without leading zero → int, fraction or
exponent → float, else string. `escape_formulas` prefixes `'` on
strings starting with `= + - @ TAB CR LF` (OWASP ASVS V1.2.10; numbers
untouched). Import parses the whole text first: any structural error
returns `-1` and leaves the collection unchanged; valid unique `_id`
values in `[1, 2^31-1]` are preserved.

**Limits**: no delimiter sniffing, no `#` comments, header required at
import, single-byte delimiter.

## JSON Lines (JSONL)

One JSON document per line (`utdb-jsonl` spec v1 — identical in all five
builds): a compact, stream-friendly export, plus row-level import with
`_id` preservation (python `to_jsonl` / `from_jsonl`).

```cpp
bool ok = users.to_jsonl("users.jsonl");
int n  = users.from_jsonl("users.jsonl", ImportMode::Merge, true);
bool rc = db->import_from("backup.json", ImportMode::Replace);
```

- `ImportMode::{Merge,Upsert,Replace}` — skip existing `_id` /
  update by `_id` / clear the target first.
- `preserve_id` keeps a valid positive integer `_id` from the row
  (`next_id` bumped past it); anything else gets an auto id.
- Blank lines are skipped; an invalid JSON line aborts the whole
  import with nothing applied (`-1`). Missing file / invalid mode →
  `-1` / `false`.
- `Database::import_from` parses the other file into a temporary
  in-memory database: its `_meta` is ignored, `Replace` drops every
  local table, rows keep their `_id`.

## Name

The project keeps the name **UTinyDB** across the five implementations
(python/, c/, cpp/, java/, php/): same format on disk, same API
vocabulary, one README at the root. The C++ headers live in
`utinydb.hpp` / `utinydb.cpp` — no rename is planned.

## Architecture

```
utinydb-cpp/
+-- include/
|   +-- utinydb.hpp         # Public API header (Doxygen reference)
+-- src/
|   +-- utinydb.cpp         # Core: Doc, Collection, Database
|   +-- utinydb_json.cpp    # JSON parser/writer
|   +-- utinydb_index.cpp   # Index engine (keys, unique, rebuild)
|   +-- utinydb_ops.cpp     # Atomic operations (ops.*)
|   +-- utinydb_aggregate.cpp # upsert / distinct / group_by
|   +-- utinydb_csv.cpp     # CSV RFC 4180
+-- tests/
|   +-- utest.h             # Mini test framework
|   +-- test_main.cpp       # Test runner (139 tests)
+-- examples/
|   +-- demo.cpp            # Usage example
+-- Makefile
```

## C vs C++ API Comparison

| C | C++ |
|---|-----|
| `UTinyDB *db = utinydb_open(path)` | `auto db = Database::open(path)` |
| `UCollection *col = utinydb_collection(db, "users")` | `auto& col = db->collection("users")` |
| `UDoc *doc = udoc_new()` | `Doc doc;` |
| `udoc_set_str(doc, "k", "v")` | `doc.set_str("k", "v")` |
| `uprintf("Hello %s\n", name)` | `println("Hello {}", name)` |
| `UVec *r = ucol_find(col, q)` | `auto r = col.find(q)` |
| `ucol_foreach(r, d) { ... }` | `for (auto* d : r) { ... }` |
| `uvec_free(r); udoc_free(doc); utinydb_close(db)` | RAII (automatic) |
| `ucol_create_unique_index(...)` | `col.create_unique_index("email")` |
| `UTINYDB_ERR_CONSTRAINT` | `UniqueError` / `ConstraintError` |

## Specs

| Feature | Status |
|---|---|
| C++17, Prism only (header-only dep) | OK |
| JSON file storage (human-readable, atomic) | OK |
| CRUD + query operators + sort/limit/offset | OK |
| Aggregations (min, max, avg, sum, distinct, group_by) | OK |
| Versioned file format `_meta` (v1), cross-language | OK |
| `_id` policy: repair, immutability, validation | OK |
| Field indexes (single/composite/unique, persisted) | OK |
| Schema + light foreign keys | OK |
| Hooks, query cache, atomic operations (ops) | OK |
| CSV RFC 4180 + JSONL + import/export | OK |
| Predictable state on invalid file (empty database) | OK |
| RAII, const-correct API, Prism output | OK |
| 139 tests passing (incl. ASan/UBSan) | OK |

## Licence

MIT
