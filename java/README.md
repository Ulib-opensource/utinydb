# UTinyDB — Java

Lightweight JSON document database in Java 17+, same file format and API
vocabulary as the [Python](../python/), [C](../c/), [C++](../cpp/) and
[PHP](../php/) builds. **Zero dependencies** — only a JRE.

```bash
cd java
make test      # build + run the suite (129 tests)
make demo      # runnable tour of the API
make bench     # micro-benchmark
make clean
```

Documentation style: **Javadoc** (`/** … */` with a one-sentence summary
first, then `@param` / `@return` / `@throws`, the Oracle/Guava
convention — summary in third person, tags in declaration order). This
README is the narrative reference: error policy, ownership rules and
per-feature guides.

## Contents

1. [Dependencies](#dependencies) · [Quick start](#quick-start)
2. [API](#api)
   - [Database](#database) · [Error policy](#error-policy-one-rule-per-situation)
   - [Collections](#collections) · [Documents](#documents-doc) · [CRUD](#crud)
   - [Schema + foreign keys](#schema--foreign-keys) · [Hooks](#hooks-beforeafter)
   - [Query cache](#query-cache) · [Indexes](#indexes) · [Atomic operations](#atomic-operations)
   - [Transactions](#transactions) · [Migrations](#migrations) · [Storage & codecs](#storage--codecs)
3. [File format & `_id` policy](#file-format--id-policy) · [Concurrency](#concurrency)
4. [CSV](#csv-rfc-4180) · [JSONL](#json-lines-jsonl) · [Benchmarks](#benchmarks)
5. [Limits](#limits--what-this-is-not-for) · [Licence](#licence)

## Dependencies

- **Java 17+** (any JRE — the tests even run on a bare runtime).
- The Makefile prefers `javac`; when no JDK is installed it falls back
  to the bundled Eclipse compiler (`tools/ecj.jar`, ~3 MB), which
  compiles on any JRE. No Maven/Gradle, no network.

## Quick Start

```java
import utinydb.*;

try (Database db = Database.open("data.json")) {
    Collection users = db.collection("users");   // creates on first use

    Doc alice = new Doc();
    alice.setStr("name", "Alice");
    alice.setInt("age", 30);
    users.insert(alice);                         // clone + auto-increment _id

    Doc q = new Doc();
    q.setStr("name", "Alice");
    Doc found = users.findOne(q);

    users.updateById(1, new Doc().setInt("age", 31));
}
```

The JSON file is human-readable and versioned (identical across the
five implementations):

```json
{
  "_meta": { "version": 1 },
  "users": [ { "_id": 1, "name": "Alice", "age": 30 } ]
}
```

## API

### Database

```java
Database db = Database.open("data.json");          // open/create file
Database db = Database.open(path, new OpenOptions()
        .pretty(true).autoSave(true)
        .backup(false).readOnly(false)
        .maxFileBytes(256L << 20));
Database db = Database.memory();                    // in-memory only
// close() flushes pending changes (try-with-resources friendly)

db.save();            // -> boolean, never throws
db.reload();          // -> boolean, never throws
db.exportTo("b.json");// -> boolean
db.compact();         // -> boolean, canonical compact rewrite
db.beginBatch();      // defer auto-save...
db.endBatch();        // ...flush once at the end -> boolean
db.isDirty();         // unsaved changes pending?
db.lastSaveOk();      // status of the last save/compact
```

**Collections**

```java
Collection users = db.collection("users");         // CREATES on first use
Collection users = db.requireCollection("users");  // never creates,
                                                   // throws NoSuchElementException
db.findCollection("users");                        // -> Collection or null
db.drop("users");
db.collectionCount();
```

**Collection names** must match `[A-Za-z_][A-Za-z0-9_-]{0,63}` —
anything else makes `collection()` throw `IllegalArgumentException`;
the JSON parser rejects them as a parse error instead of throwing.
`_meta` is reserved for the file format.

### Error policy (one rule per situation)

| Situation | Behaviour |
|---|---|
| empty / `_meta` / invalid-charset collection name | throws `IllegalArgumentException` |
| `requireCollection()` on a missing name | throws `NoSuchElementException` |
| `open()` — path unusable (directory, missing parent dir, unreadable, bigger than `maxFileBytes`) | returns `null` |
| `open()` — invalid **content** (bad JSON / bad version / bad `_id`) | loads as an **empty** database (best-effort, documented) |
| `save()` / `reload()` / `exportTo()` / `compact()` / `endBatch()` | `boolean`, never throw (I/O error, disk full, permission denied, read-only refusal → `false`) |
| auto-save failure (incl. `close()`) | silent by design; check `save()` / `lastSaveOk()` in normal flow |
| Schema / FK violation on insert or update | throws `ConstraintException` (`RuntimeException`) |

```java
try {
    users.schema(Map.of("email", FieldSpec.of(ValType.STRING).required()));
    users.insert(new Doc());               // missing required email
} catch (ConstraintException e) {
    // schema / FK / unique violations share this type
}
```

### Documents (Doc)

```java
Doc doc = new Doc();

// Setters (_id writes ignored once the doc has a real id)
doc.setStr("name", "Alice");
doc.setInt("age", 25);
doc.setDbl("score", 95.5);
doc.setBool("active", true);
doc.setNull("email");

// Lenient getters (default when missing)
String name = doc.getStr("name");    // null if missing/wrong type
long   age  = doc.getInt("age");     // 0 if missing (int + double + bool)
double sc   = doc.getDbl("score");
boolean ok  = doc.getBool("active");
ValType t   = doc.getType("age");

// Strict getters — Optional, no silent defaults
doc.tryGetStr("name");   // Optional<String>
doc.tryGetInt("age");    // OptionalLong
doc.tryGetDbl("score");  // OptionalDouble
doc.tryGetBool("active");// Optional<Boolean>

// Utilities
doc.has("name");
doc.getId();              // immutable once assigned
doc.fieldCount();
doc.removeField("key");   // ignored for "_id" on docs with an id
Doc copy = doc.copy();
doc.fields();             // unmodifiable view (insertion order)
```

### CRUD

```java
// Insert (doc is CLONED internally; one save for insertMany)
Doc stored = users.insert(doc);
List<Long> ids = users.insertMany(list);

// Find — returns live handles (see ownership notes)
Doc d = users.get(id);                 // or null
Doc d = users.findOne(query);          // or null
List<Doc> all = users.find(query);
List<Doc> all = users.findAll();
users.count();
users.exists(query);
users.existsId(id);

// Simple comparisons — never throw; missing field / wrong type = no match
users.findGt("age", 18);       // int AND double fields, numeric
users.findGte("age", 18);
users.findLt("age", 65);
users.findLte("age", 65);
users.findContains("name", "ali");
users.findHas("email");

// find with sort / limit / offset (deterministic total order + _id tiebreak)
FindOptions opts = new FindOptions()
        .sortBy("age").sortDesc(false).limit(10).offset(0);
List<Doc> page = users.find(query, opts);

// Update — merges data; "_id" in data is never applied
int  n  = users.update(query, data);       // number updated
boolean ok = users.updateById(id, data);   // false if no such id

// Delete
int  n  = users.remove(query);             // number deleted
boolean ok = users.removeById(id);         // false if no such id
users.clear();

// Aggregations
users.minInt("age"); users.maxInt("age");
users.avg("age");    users.sumInt("age");
users.distinct("role");
users.groupBy("dept", groupOpts);
```

**Ownership & mutation:** `find()` returns a fresh `List` of **live
handles** into the collection. Writing through a handle directly
bypasses `update()` and auto-save (documented escape hatch, same as the
C++ build) — prefer `update()` for writes. Handles are invalidated by
`remove()`, `clear()`, `reload()`, `drop()`.

### Schema + foreign keys

Optional per-collection validation (python `schema.py` parity), off
by default.

```java
users.schema(Map.of(
    "age",   FieldSpec.of(ValType.INT),
    "name",  FieldSpec.of(ValType.STRING).required(),
    "plan",  FieldSpec.of(ValType.STRING).defaultValue("free"),
    "role",  FieldSpec.in("admin", "user"),
    "score", FieldSpec.of(ValType.DOUBLE)));
users.schema(Map.of("age", FieldSpec.of(ValType.INT)
        .check(v -> v instanceof Long l && l >= 0 && l <= 150)));
players.foreignKey("team", "teams", "code");   // "_id" default
List<String> fields = users.schemaFields();
```

Rules (python `FieldRule`):

- `required` — missing/None value rejected on insert (default false).
- `default` — applied **on insert only** (never back-fills on
  update) and checked against the type at declaration.
- type — `bool` is **not** accepted for `int` fields; `int` **is**
  accepted for `float`/`double` fields (documented strictness).
- `in` — value must be one of the listed values.
- `check` — arbitrary predicate, must return true.

Foreign keys are validated on **insert/update only** — no cascade, no
referential repair on delete ("light FK"): a value must exist in
`refCollection.refField` (default `_id`); null/absent is allowed.

Schemas are **session-level**: they are not persisted in the file
format (reopening a database requires re-declaring them).

Violations throw `ConstraintException`.

### Hooks (before/after)

Per-collection middleware (`HookManager` python parity): callbacks
fire in registration order around `insert`, `update` and `remove`.

```java
users.before("insert", d -> { d.setStr("status", "active");
                              return null;   // or a replacement Doc
                            });
users.after("insert", d -> { /* observe */ });
users.beforeUpdateOps(ops -> { /* read-only list */ });
```

- `before("delete")` return value is discarded (python ignores it
  too) — in-place mutations still apply. `after_*` observe only.
- **Throwing a RuntimeException from a hook aborts the operation**;
  work already committed earlier in the same call stays committed
  (python exceptions propagate the same way).
- The ops path (`updateOps`) runs `beforeUpdateOps` (read-only
  list) plus `afterUpdate` per document.
- `clear()` does not fire delete hooks (python's `clear()` either).

### Query cache

Optional LRU result cache (`QueryCache` python parity), off by
default.

```java
QueryCache cache = db.enableQueryCache(128);  // < 1 throws IAE
long h = cache.hits(), m = cache.misses();
int n = cache.size();
db.disableQueryCache();             // keeps entries + counters
cache.clear();
db.invalidateCache("users");        // null = everything
```

`find(Doc)` and `find(Doc, FindOptions)` are cached; `findAll()`
is not.

- Only **document conditions** are cached; the fluent builder path is
  never cached (python's fluent `Query` has no stable key).
- Key = (collection, condition, options): any `FindOptions` change
  (sort/limit/offset) is a separate entry.
- LRU eviction beyond `maxSize` (>= 1, else error); `disable`
  keeps entries **and** hit/miss counters (python parity).
- Entries **borrow the live handles** `find()` already returns and
  are invalidated by every mutation of the affected collection —
  a hit is always exactly what a fresh find would return.

### Indexes

Per-collection field indexes (python `index.py` parity), **persisted
in `_meta.indexes`** and rebuilt eagerly at open. The index identity
is the field list (names are not part of the file format).

```java
Collection users = db.collection("users");
users.createIndex("email");                  // non-unique (varargs)
users.createUniqueIndex("email");            // unique
users.createIndex("city", "age");            // composite, ordered key
users.createIndex("counters.views");         // dot path into objects

List<IndexInfo> infos = users.indexes();     // fields + unique flag
users.dropIndex("email");                    // unknown = no-op

Doc q = new Doc();
q.setStr("email", "a@x");
users.find(q);                               // accelerated automatically
```

Semantics (identical in Python / C / C++ / PHP):

* **Key** = canonical tuple of the field values **in declaration
  order**; dot paths walk into nested objects; a missing field is a
  distinct sentinel (never equal to null). Numbers are canonical
  (`5` ≡ `5.0`) so int/double lookups match.
* **Unique**: a second document with the same key throws
  `UniqueException` — checked **before** the document is stored, so a
  failed insert never mutates the collection. Creating a unique index
  over data that already violates it throws and the index is **not
  stored**. `UniqueException extends ConstraintError` (python
  `UniqueError < ConstraintError`).
* Maintenance: insert checks unique first then appends; update
  rebuilds after commit; remove deletes the old key; `clear()` resets
  the whole index.
* **Persistence**: the writer emits `_meta.indexes` in the shared
  C/Java file shape; at open every declaration is restored eagerly and
  a violation makes `load()` fall back to an **empty database**
  (documented policy, same as C++/PHP).
* `find`/`findOne` use the index automatically when the condition
  covers the declared fields (single-field: exact key; composite:
  same field set — resolved in declaration order), then re-filter with
  the normal matcher.

### Atomic operations

MongoDB-style update operators (`ops.*` python parity), applied in
order; validation runs before anything is committed:

```java
List<Op> ops = List.of(
    Op.set("role", "admin"),
    Op.unset("temp"),
    Op.increment("score", 10),
    Op.push("tags", "vip"),
    Op.renameField("name", "full_name"));
int n = users.updateOps(query, ops);           // dot paths work
boolean ok = users.updateByIdOps(id, ops);
```

Available: `set`, `unset`, `increment`, `decrement`, `push`, `pull`,
`addToSet`, `min`, `max`, `toggle`, `currentTimestamp`, `removeField`,
`renameField` (13, one per language).

### Transactions

Snapshot semantics (python `db.transaction()`): `db.begin()` shadows the
live collections, `db.transaction(tx -> { ... })` runs a block under that
shadow and commits on success / rolls back on failure,
`db.inTransaction()` reports the state. A failed save rolls back
automatically and throws `TransactionException`.

```java
db.begin();
Collection users = db.collection("users");   // shadowed
/* ... mutations ... */
db.transaction(tx -> { /* nested = no-op join */ });
```

* Nested begins are a **no-op join**; double finish throws
  `TransactionException("transaction already finished")`.
* `db.close()` with an unfinished outermost transaction **rolls back**.

### Migrations

The live file-format version is `db.version()` (writer emits it, parser
validates it, legacy files = 1). The registry is process-global:

```java
Database.registerMigration(1, 2, d -> { /* ... */ });
int v = db.migrate(2, d -> { ... });   // one-shot (Consumer runs once)
int v2 = db.migrate(3);                // chain walk
```

* Errors: downwards / missing link / bad step throw
  `MigrationException` (python messages preserved).
* `Database.clearMigrations()`; `Database.maxSupportedVersion()` =
  `max(FORMAT_VERSION, registry to)` (python V2DB analogue).
* `OpenOptions::autoMigrate` walks the chain at open; a bad step makes
  the open return `null` — python `auto_migrate=True`.

### Storage & codecs

* **File lock** — `OpenOptions::fileLock`: exclusive non-blocking
  `<path>.lock` held until close (python `file_lock=True`); a second
  opener throws `StorageException`.
* **Observability** — `db.size()` (backing-file bytes) and
  `db.changedExternally()` (freshness stamp refreshed on load/save/
  reload) — python `size()` / `changed_externally()`.
* **Codecs** — `OpenOptions::codec` + `passphrase`: `Codec.GZIP`
  (`UTDBZ1:` + base64(gzip)) or `Codec.ENCRYPT` (`UTDBE1:` +
  base64(nonce16 ∥ SHA-256-keystream XOR)) — byte-compatible with
  python. Plain files load with a codec configured; codecs are
  file-only (rejected with a custom storage).
* **Pluggable storage** — `Storage` interface (`load`/`save`/`stamp`),
  `Database.open(Storage, opts)`; built-ins `FileStorage` (atomic
  writes = python `JSONStorage`) and `CachingStorage` (write-through
  cache = python `CachingMiddleware`) with `invalidate()`.

## File format & `_id` policy

Identical to the other implementations:

```json
{
  "_meta": { "version": 1 },
  "users": [ { "_id": 1, "name": "Alice" } ],
  "logs": []
}
```

- `_meta.version` newer than the build → file rejected (empty db).
- `_id` must be a unique positive integer ≤ 2147483647; missing ids
  are repaired with the next auto-increment value; duplicates reject
  the file (hand-edited content).
- `insert()` ignores a user-supplied `_id`; `update()` never applies an
  `_id` field; `setInt("_id", ...)` on a document that already has an
  id is ignored.
- Writes are atomic: `tmp` file → `fsync` → `rename`. Optional
  `<file>.bak` keeps the previous version (`OpenOptions.backup`).

## Concurrency

Single-threaded: no internal locking. Do not use one `Database` from
several threads. Multi-process access is NOT supported (last writer
wins); saves are atomic so a reader never sees a torn file.

## CSV (RFC 4180)

RFC 4180 import/export (`utdb-csv` spec v1 — identical in all five
builds; shared binary fixtures in `../c/tests/fixtures/*.csv`).

```java
CsvOptions o = new CsvOptions();
o.delimiter = ";"; o.escapeFormulas = true; o.bom = true;

String text = c.toCsv(o);
c.exportCsv("users.csv", o);               // false on I/O error
int n = c.fromCsv(text, o);                // >= 0 rows, -1 = error (atomic)
int m = c.importCsv("users.csv", o);
```

**Guarantees** — UTF-8, CRLF endings, minimal quoting, optional header,
columns = union of fields with `_id` first, spaces are data. Reading
accepts CR/LF/CRLF, skips blank lines, ignores the UTF-8 BOM and keeps
the last record without terminator. **A quoted field is always a
string** (`"007"`, `""`, `"30"`); inference maps empty → null,
`true/false` → boolean, integer without leading zero → long, fraction
or exponent → double, else string. `escapeFormulas` prefixes `'` on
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

```java
boolean ok = users.toJsonl("users.jsonl");
int n  = users.fromJsonl("users.jsonl", ImportMode.MERGE, true);
boolean rc = db.importFrom("backup.json", ImportMode.REPLACE);
```

- `ImportMode.{MERGE,UPSERT,REPLACE}` — skip existing `_id` /
  update by `_id` / clear the target first.
- `preserveId` keeps a valid positive integer `_id` from the row
  (`nextId` bumped past it); anything else gets an auto id.
- Blank lines are skipped; an invalid JSON line aborts the whole
  import with nothing applied (`-1`). Missing file / invalid mode →
  `-1` / `false`.
- `Database.importFrom` parses the other file into a temporary
  in-memory database: its `_meta` is ignored, `REPLACE` drops every
  local table, rows keep their `_id`.

## Benchmarks

```bash
make bench
```

Illustrative numbers on one machine (10 000 docs) — your mileage will
vary:

| Operation | Throughput |
|---|---|
| `insert` 1k (auto-save off) | ~160 k docs/s |
| `insert` 10k (auto-save off) | ~610 k docs/s |
| `insertMany` (one save) | ~620 k docs/s |
| `find` (match on field) | ~4 ms/query (linear scan) |
| `save` (atomic, 10 k docs) | ~32 ms |
| `reload` (10 k docs) | ~110 ms |

## Limits — what this is NOT for

- **Not for large volumes**: everything is in RAM and the whole file is
  re-read on load / re-written on save. A few MB of JSON (tens of
  thousands of documents) is the intended envelope.
- **Not multi-process**: several processes on the same file means
  last-writer-wins races.
- **Not ACID (durable)**: atomic saves protect against *torn files*;
  F7 snapshot transactions give single-process commit/rollback (see
  [Transactions](#transactions)), but there is no WAL/replication.
- **Single-threaded**: no internal locks (see Concurrency).
- **Intended for**: configuration stores, small tools, caches,
  prototypes, embedded/edge scripts — not a system of record.

## Name

The project keeps the name **UTinyDB** across the five implementations
(python/, c/, cpp/, java/, php/): same format on disk, same API
vocabulary, one README at the root.

## Licence

Same as the repository root.
