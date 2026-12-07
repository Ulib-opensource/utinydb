# UTinyDB — Java

Lightweight JSON document database in Java, same file format and API
vocabulary as the [Python](../python/), [C](../c/) and
[C++](../cpp/) builds. **Zero dependencies** — only a JRE.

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
    users.insert(cloned);                        // clone + auto-increment _id

    Doc q = new Doc();
    q.setStr("name", "Alice");
    Doc found = users.findOne(q);

    users.updateById(1, new Doc().setInt(...));  // see full API below
}
```

```bash
cd java
make test      # build + run the suite (73 tests)
make demo      # runnable tour of the API
make bench     # micro-benchmark
make clean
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

### Collections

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
```

**Ownership & mutation:** `find()` returns a fresh `List` of **live
handles** into the collection. Writing through a handle directly
bypasses `update()` and auto-save (documented escape hatch, same as the
C++ build) — prefer `update()` for writes. Handles are invalidated by
`remove()`, `clear()`, `reload()`, `drop()`.

### Error policy (one rule per situation)

| Situation | Behaviour |
|---|---|
| empty / `_meta` / invalid-charset collection name | throws `IllegalArgumentException` |
| `requireCollection()` on a missing name | throws `NoSuchElementException` |
| `open()` — path unusable (directory, missing parent dir, unreadable, bigger than `maxFileBytes`) | returns `null` |
| `open()` — invalid **content** (bad JSON / bad version / bad `_id`) | loads as an **empty** database (best-effort, documented) |
| `save()` / `reload()` / `exportTo()` / `compact()` / `endBatch()` | `boolean`, never throw (I/O error, disk full, permission denied, read-only refusal → `false`) |
| auto-save failure (incl. `close()`) | silent by design; check `save()` / `lastSaveOk()` in normal flow |

## File format & `_id` policy

Identical to the other implementations:

```json
{
  "_meta": { "version": 1 },
  "users": [ {"_id": 1, "name": "Alice"} ],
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

## Limits — what this is NOT for

- **Not for large volumes**: everything is in RAM and the whole file is
  re-read on load / re-written on save. A few MB of JSON (tens of
  thousands of documents) is the intended envelope.
- **Not multi-process**: several processes on the same file means
  last-writer-wins races.
- **Not ACID**: atomic saves protect against *torn files*, not against
  partial rollback — `beginBatch()`/`endBatch()` gives "one write at
  the file level", not transactions.
- **Single-threaded**: no internal locks (see Concurrency).
- **Intended for**: configuration stores, small tools, caches,
  prototypes, embedded/edge scripts — not a system of record.

## Name

The project keeps the name **UTinyDB** across the four implementations
(python/, c/, cpp/, java/): same format on disk, same API vocabulary,
one README at the root.

## Licence

Same as the repository root.
