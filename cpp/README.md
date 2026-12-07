# UTinyDB (C++)

Lightweight JSON document database in C++17. Single external dependency.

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
    auto db = Database::open("data.json");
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
Python/C/C++ implementations):

```json
{
  "_meta": {"version": 1},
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

**Error policy (one rule per situation):**

| Situation | Behaviour |
|---|---|
| Empty / `_meta` / invalid-charset collection name | throws `std::invalid_argument` |
| `const collection()` on a missing name | throws `std::out_of_range` |
| `open()` — path unusable (directory, missing parent dir, unreadable, bigger than `max_file_bytes`) | returns `nullptr` |
| `open()` — file with invalid **content** (bad JSON / bad version / bad `_id`) | loads as an **empty** database (best-effort, documented) |
| `save()` / `reload()` / `export_to()` / `compact()` / `end_batch()` | `bool`, never throw (I/O error, disk full, permission denied, read-only refusal → `false`) |
| auto-save failure (incl. destructor) | silent by design; check `save()` / `last_save_ok()` in normal flow |

```cpp
OpenOptions opts;
opts.pretty         = true;    // indented output
opts.auto_save      = true;    // save after each mutation
opts.backup         = false;   // keep <file>.bak of the previous version
opts.read_only      = false;   // refuse all disk writes (save() -> false)
opts.max_file_bytes = 256 << 20;  // load guard (default 256 MiB)
auto db = Database::open("data.json", opts);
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

### Iterating Results

```cpp
auto results = col.find(query);
for (auto* doc : results) {
    println("{}", doc->get_str("name"));
}
```

### Aggregations

```cpp
col.min_int("age");
col.max_int("age");
col.avg("age");
col.sum_int("score");
```

## Build

```bash
make test           # Build + run tests (70 tests)
make test-asan      # AddressSanitizer + UBSan
make test-valgrind  # Memory leak check
make demo           # Build and run example
make clean
```

Adjust the Prism dependency path in the Makefile (`PRISM_INC`) to match your setup.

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
- **Not ACID**: atomic saves protect against *torn files* (crash mid-write),
  but there are no transactions spanning several operations — use
  `begin_batch()`/`end_batch()` for "one write or none at the file level",
  not for partial rollback of in-memory state.
- **Single-threaded**: no internal locks (see Concurrency).
- **Intended for**: configuration stores, small tools, caches, prototypes,
  embedded/edge scripts — not a system of record.

## Name

The project keeps the name **UTinyDB** across the three implementations
(python/, c/, cpp/): same format on disk, same API vocabulary, one README
at the root. The C++ headers live in `utinydb.hpp` / `utinydb.cpp` — no
rename is planned.

## Architecture

```
utinydb-cpp/
+-- include/
|   +-- utinydb.hpp         # Public API header
+-- src/
|   +-- utinydb.cpp         # Core: Doc, Collection, Database
|   +-- utinydb_json.cpp    # JSON parser/writer
+-- tests/
|   +-- utest.h             # Mini test framework
|   +-- test_main.cpp       # Test runner
|   +-- test_doc.cpp        # Doc tests
|   +-- test_crud.cpp       # CRUD tests
|   +-- test_aggregation.cpp # Aggregation tests
|   +-- test_persistence.cpp # File I/O tests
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

## Specs

| Feature | Status |
|---|---|
| C++17, Prism only (header-only dep) | OK |
| JSON file storage (human-readable) | OK |
| CRUD (insert, find, update, delete) | OK |
| Query by field equality | OK |
| Auto-incrementing _id | OK |
| Multiple value types (string, int, double, bool, null) | OK |
| Auto-save mode | OK |
| File persistence via std::filesystem | OK |
| Aggregations (min, max, avg, sum) | OK |
| In-memory mode (no file) | OK |
| Export/reload | OK |
| Range-based for iteration | OK |
| RAII (no manual free) | OK |
| Output via Prism (println) | OK |
| Atomic save (tmp + fsync + rename) | OK |
| Versioned file format `_meta` (v1), cross-language | OK |
| `_id` policy: repair, immutability, validation | OK |
| Predictable state on invalid file (empty database) | OK |
| 58 tests passing | OK |

## File format & `_id` policy

See [`python/README.md`](../python/README.md) — the format is identical
across implementations:

* `_meta.version` > `FORMAT_VERSION` → the database loads as empty.
* Documents with a missing `_id` are repaired (auto-assigned); duplicate or
  non-positive `_id` → empty database (documented best-effort parsing).
* `insert()` ignores a user-supplied `_id`; `update()` merges fields but can
  never change `_id`.

## Concurrency

Single-threaded: no internal locking, unlike a thread-safe wrapper.
Concurrent access from several threads or processes can corrupt data —
serialize access yourself (saves are atomic: a reader sees the old or the
new file, never a torn one).

## Licence

MIT
