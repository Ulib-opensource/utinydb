# UTinyDB (Python)

JSON document database — zero dependency, Python ≥ 3.10.
Same file format and API vocabulary as the [C](../c/), [C++](../cpp/),
[Java](../java/) and [PHP](../php/) builds.

```bash
pip install -e . && pytest tests/ -q        # 288 tests
```

Documentation style: **Google-style docstrings** (PEP 257 summary-first,
`Args:` / `Returns:` / `Raises:` sections) — the convention of requests,
Flask and FastAPI; renderable as-is by Sphinx + `napoleon`.

## Contents

1. [Quick start](#quick-start)
2. [TinyDB-compatible API](#tinydb-compatible-api)
3. [API reference](#api-reference)
   - [UTinyDB](#utinydb) · [Collection](#collection) · [Query & where](#query--where)
   - [ops](#ops-atomic-operations) · [Errors](#errors) · [Storage & middlewares](#storage--middlewares)
4. [Guides](#guides)
   - [File format](#file-format) · [`_id` policy](#id-policy) · [Type semantics](#type-semantics)
   - [Indexes](#indexes) · [Schema & foreign keys](#schema--foreign-keys) · [Hooks](#hooks)
   - [Query cache](#query-cache) · [Transactions](#transactions) · [Concurrency](#concurrency-model)
   - [CSV](#csv-rfc-4180) · [JSONL](#json-lines-jsonl) · [Migrations](#migrations)
5. [Tests](#tests) · [When NOT to use](#when-not-to-use) · [Licence](#licence)

---

## Quick start

```python
from utinydb import UTinyDB, Query, where

db = UTinyDB('data.json')
users = db['users']                    # or db.table('users') / db.collection(...)

users.insert({'name': 'Alice', 'age': 25, 'role': 'admin'})

users.find({'role': 'admin'})                          # dict conditions
users.find(where('age') >= 18, order_by='-age')        # fluent conditions
users.find_one(where('name').contains('Ali'))          # first match only
```

```bash
pip install utinydb
```

### TinyDB-compatible API

```python
from utinydb import UTinyDB, Query

db = UTinyDB('data.json')
User = Query()

db.insert({'name': 'Alice'})          # default table ('_default')
db.search(User.name == 'Alice')
db.all()
db.get(doc_id)                        # doc_id == _id
db.remove(User.age > 60)
db.truncate()

users = db.table('users')             # == db['users'] == db.collection('users')
users.search(User.name == 'Alice')
users.all(); users.remove(...); users.truncate()
```

---

## API reference

### UTinyDB

```python
UTinyDB(path=None, *, storage=None, middlewares=None,
        pretty=True, auto_save=True, backup=False, encoding='utf-8',
        file_lock=False, query_cache=False, cache_size=128,
        max_query_rows=None, auto_migrate=False)
```

| Parameter | Meaning |
|---|---|
| `path` | JSON file; `None` + `storage=MemoryStorage()` = in-memory |
| `storage` | custom backend (`StorageBase.load()/save(data, meta)`) |
| `middlewares` | list of `Codec` (gzip/encryption) and `Middleware` (wrappers) |
| `pretty` | indented output (default `True`) |
| `auto_save` | persist after every mutation (default `True`) |
| `backup` | keep `<file>.bak` before each save |
| `file_lock` | exclusive inter-process lock (second open → `StorageError`) |
| `query_cache` / `cache_size` | enable LRU query cache (default off / 128) |
| `max_query_rows` | row budget for one query (opt-in cost guard) |
| `auto_migrate` | run registered migration chain at open |

**Context manager** — `with UTinyDB('data.json') as db:` closes on exit.

**Collections**

```python
db.collection(name)      # == db.table(name) == db[name]; creates on use
db.collections()         # list[str]  (== db.tables())
db.drop(name) -> bool    # True if the collection existed
```

**Default-table proxies** (TinyDB compat): `db.insert`,
`db.insert_many`, `db.all`, `db.search`, `db.get`, `db.count`,
`db.remove`, `db.truncate`.

**Persistence**

```python
db.save()                      # atomic: tmp + fsync + rename
db.reload()                    # re-read from disk
db.changed_externally()        # file changed since our last read/write?
db.export_to('backup.json')    # full dump incl. _meta
db.import_from('backup.json', mode='merge')   # merge | upsert | replace
blob = db.dumps(); db2.loads(blob)           # in-memory round-trip
db.close()
```

**Query cache** — `db.enable_query_cache(cache_size=128) -> QueryCache`,
`db.disable_query_cache()`, `db.query_cache` (property, `None` when off).

**Transactions** — see [Transactions](#transactions):
`db.transaction()` (context manager), `db.begin()`.

**Migrations** — see [Migrations](#migrations):
`db.version`, `db.migrate(target=None, fn=None)`,
`UTinyDB.migration(from_version, to_version)` (class decorator).

### Collection

All methods below are on `users = db['users']`.

**CRUD**

```python
users.insert(doc, preserve_id=False) -> dict       # deep copy stored
users.insert_many(docs, preserve_id=False) -> list[dict]
users.get(doc_id) -> dict | None
users.all() -> list[dict]                          # deep copies
users.update(condition, data) -> int               # data: dict | Operation | list[Operation]
users.update_by_id(doc_id, data) -> bool
users.update_many(condition, data) -> int
users.upsert(condition, data) -> dict              # insert when no match
users.remove(condition) -> int                     # == delete(...)
users.delete_by_id(doc_id) -> bool
users.clear()                                      # == truncate()
```

`_id` is never modified by `update` (see [`_id` policy](#id-policy)).

**Query**

```python
users.find(condition=None, *, order_by=None, limit=None,
           offset=None, fields=None, exclude=None) -> list[dict]
users.find_one(condition=None, **kwargs) -> dict | None
users.search(condition=None, **kwargs) -> list[dict]   # TinyDB alias of find
users.count(condition=None) -> int
users.exists(condition) -> bool
```

* `condition` — dict (equality, nested `{'address': {'city': 'NYC'}}`
  matches sub-documents; dotted keys address nested fields in `Query`),
  `Query` object, or `None` (all documents).
* `order_by` — `'-age'` / `['city', '-age']` (prefix `-` = descending);
  total order across types, missing first, `_id` tiebreak.
* `fields` / `exclude` — projection (mutually exclusive).
* Results are **deep copies** — mutate freely.
* Indexes (when declared) accelerate equality lookups transparently
  (see [Indexes](#indexes)).

**Aggregates**

```python
users.min('age'); users.max('age')
users.avg('age'); users.sum('score')
users.distinct('role', condition=None) -> list
users.group_by('dept', count=True,
               avg='salary', sum='score', min='age', max='age',
               where=condition) -> list[dict]
```

Missing / non-numeric values are skipped; `avg` of nothing → `None`.

**Schema & indexes** — see the dedicated guides below.

```python
users.schema({...}); users.schema_fields() -> list[str]
users.foreign_key(field, ref_collection, ref_field='_id')
users.create_index('email')                 # str or list[str] (composite)
users.create_unique_index('email')
users.drop_index('email')
users.indexes() -> list[{'fields': [...], 'unique': bool}]
```

**Hooks** — see [Hooks](#hooks).

```python
@users.before('insert')                     # decorator form
def _add_status(doc): doc['status'] = 'active'

users.after('update', fn)                   # direct form; ops: before_update_ops
```

**Import / export**

```python
users.to_jsonl('u.jsonl'); users.from_jsonl('u.jsonl', mode='upsert')
users.to_csv('u.csv'); users.to_csv_string(header=True, delimiter=',',
                    escape_formulas=False, bom=False)
users.from_csv('u.csv'); users.from_csv_string(text, infer_types=True)
users.to_list(); users.from_list([...])
```

### Query & where

```python
from utinydb import Query, where

where('age') >= 18              # shortcut: where(field) returns a Query
User = Query()
User.name == 'Alice'            # equality
User.age != 30                  # inequality
User.age > 18; >= 18; < 65; <= 65
User.name.contains('Ali')       # substring
User.name.startswith('Al'); User.name.endswith('ce')
User.role.is_in(['admin', 'user']); User.role.not_in(['guest'])
User.tags.has_item('vip'); User.tags.has_all(['vip', 'new'])
User.name.matches('^A.*')       # regex
User.email.exists()             # field present (any type)

# Combinators
adult_admins = (where('age') >= 18) & (where('role') == 'admin')
specials     = (where('role') == 'root') | (where('age') > 90)
not_guest    = ~(where('role') == 'guest')

# Nested fields
where('address.city') == 'NYC'  # dot path walks into objects
```

Comparison against a missing field or a wrong type never raises —
the condition simply does not match (see [Type semantics](#type-semantics)).

### ops (atomic operations)

```python
from utinydb import ops

users.update({'role': 'admin'}, [
    ops.set('role', 'admin'),        ops.unset('temp'),
    ops.increment('score', 10),       ops.decrement('score', 5),
    ops.push('tags', 'vip'),          ops.pull('tags', 'vip'),
    ops.add_to_set('tags', 'vip'),    ops.toggle('active'),
    ops.min('age', 18),               ops.max('age', 99),
    ops.rename_field('name', 'full_name'),
    ops.current_timestamp('seen'),
])
# dot paths work everywhere: ops.set('address.city', 'Paris')
```

Each op is a small `Operation` object (`ops.increment(...)` …) applied
in order; the update is validated (schema/FK) before anything is
committed — a rejected update never leaves a half-modified document.

### Errors

```
UTinyDBError                 base class — catch this to cover everything
├── QueryError               bad condition/update, immutable _id, bad name
├── TransactionError         commit/rollback failure
├── ConstraintError          schema / FK / unique violation
│   └── UniqueError          duplicate on unique index
├── StorageError             I/O, lock, backend failure
└── SerializationError       malformed JSON / bad file format / bad _id
```

```python
from utinydb import UTinyDBError, ConstraintError, UniqueError

try:
    users.create_unique_index('email')
except UniqueError as e:       # UniqueError IS-A ConstraintError
    ...
```

### Storage & middlewares

```python
from utinydb import (UTinyDB, JSONStorage, MemoryStorage,
                     CachingMiddleware, CompressionMiddleware,
                     EncryptionMiddleware)

UTinyDB('data.json')                                  # default JSON backend
UTinyDB(storage=MemoryStorage())                      # in-memory
UTinyDB(storage=JSONStorage('d.json', pretty=False))

UTinyDB('data.json', middlewares=[
    CompressionMiddleware(),          # gzip content codec (UTDBZ1: prefix)
    EncryptionMiddleware('secret'),   # passphrase codec (UTDBE1: prefix)
    CachingMiddleware(),              # read cache, write-through
])
```

Custom backends implement `StorageBase.load()/save(data, meta)`; codecs
transform the serialized text; middlewares wrap a backend. Writes are
**atomic** everywhere: temp file → `flush` + `fsync` → `rename` (+ directory
fsync on POSIX). `backup=True` keeps a `.bak` before each save.

---

## Guides

### File format

Human-readable JSON, identical across the five implementations:

```json
{
  "users": [
    {"_id": 1, "name": "Alice", "age": 25}
  ],
  "_meta": {
    "version": 1,
    "indexes": {
      "users": [{"fields": ["email"], "unique": true}]
    }
  }
}
```

* **Tables** — every root key except `_meta` is a collection: a list of
  document objects. `_meta` is reserved (`db.collection('_meta')` raises).
* **`_meta.version`** — file format version (`UTinyDB.FORMAT_VERSION`,
  currently 1). Files with a *newer* version are rejected with
  `SerializationError`; older files (no `_meta`) load as version 1.
* **`_meta.indexes`** — index declarations are persisted and rebuilt at
  open (unique indexes are re-verified; a hand-edited file violating
  uniqueness raises `UniqueError` at open time).
* **Special type encodings** — one-key markers decoded on load:

  | Python type | On disk |
  |---|---|
  | `datetime` | `{"$datetime": "2026-03-02T14:30:15"}` |
  | `date` / `time` | `{"$date": "…"}` / `{"$time": "…"}` |
  | `bytes` | `{"$bytes": "<base64>"}` |
  | `set` | `{"$set": [...]}` (sorted) |
  | `Decimal` | `{"$decimal": "19.99"}` |

* **Compatibility** — unknown `_meta` members are ignored; a v1 file
  written by any of the five implementations loads in the others.

### `_id` policy (doc IDs)

* `_id` is a **positive integer**, unique per collection — it *is* the
  TinyDB `doc_id` (`db.get(doc_id)`).
* User-supplied `_id` on `insert` is **ignored** (auto-increment wins),
  unless `preserve_id=True` (used by imports).
* `_id` is **immutable**: any update touching it raises `QueryError`.
* At load: missing `_id` → repaired (auto-assigned); duplicate or
  non-positive `_id` → `SerializationError`.
* `next_id = max(_id) + 1` is recomputed at open/reload; within a session
  deleted ids are never reused.

### Type semantics (documented)

* **Equality** follows Python `==`: `1 == True`, `1 == 1.0` match;
  `'1' != 1`.
* **Ordering never raises.** Sort order is a total order across types:
  missing/`None` < numbers/bools < strings < datetimes < bytes < lists <
  dicts < other. Mixed-type comparisons that would raise `TypeError`
  simply do not match.
* **datetimes**: naive and aware values never compare across kinds
  (queries return no match instead of raising); sorting compares ISO
  strings.
* **bytes** round-trip via base64; `Decimal` keeps exactness.

### Indexes

Indexes are per-collection, declared with `create_index` /
`create_unique_index`, **persisted in `_meta.indexes`** and rebuilt
eagerly when the database opens.

```python
users.create_unique_index('email')             # single field
users.create_index(['city', 'age'])            # composite (ordered key)
users.indexes()                                # [{'fields': ['email'],
                                               #   'unique': True}]
users.drop_index('email')

users.find({'email': 'a@x'})                  # accelerated automatically
```

Semantics (identical in C / C++):

* **Key** = tuple of the field values **in declaration order**; dot paths
  walk into nested objects (`counters.views`); a missing field is a
  distinct sentinel (never equal to `null`).
* Numbers are canonical (`5` ≡ `5.0`), so int/double lookups match.
* **Unique**: a second document with the same key raises `UniqueError`
  (`ConstraintError` base) — checked **before** the document is stored,
  so a failed insert never mutates the collection. A unique index created
  over data that already violates it fails and is *not* stored.
* Insert order: unique checks run first, then the document is appended
  to every index. Updates rebuild affected keys after the commit;
  deletes remove the old key. `clear()` / `truncate()` reset the whole
  index registry (python parity — declared indexes are dropped).
* On open, `_meta.indexes` is restored and every index rebuilt from the
  documents; a violation raises `UniqueError` at open time.
* Composite lookups match on the declared key order or on the same
  *set* of fields; a condition on a strict subset falls back to a scan.

### Schema & foreign keys

```python
users.schema({
    'email': {'type': str, 'required': True},
    'age':   {'type': int, 'check': lambda v: 0 <= v <= 150},
    'role':  {'in': ['admin', 'user'], 'default': 'user'},
})
users.foreign_key('team_id', 'teams')          # light FK, refs teams._id

users.insert({'email': 'a@b.c'})               # → ConstraintError if invalid
```

* `required` — missing/None rejected on insert (default false).
* `default` — applied **on insert only** (never back-fills on update)
  and checked against the type at declaration (`QueryError`).
* type — `bool` is **not** accepted for `int` fields; `int` **is**
  accepted for `float` fields (documented strictness).
* `in` — value must be one of the listed values.
* `check` — arbitrary predicate, must return true.
* Foreign keys are validated on **insert/update only** — no cascade, no
  referential repair on delete ("light FK"): the value must exist in
  `ref_collection.ref_field` (default `_id`); None/absent is allowed.
* Schemas are **session-level** (not persisted); a rejected update never
  leaves a half-modified document.

Violations raise `ConstraintError` (`UniqueError` for unique indexes).

### Hooks

Per-collection middleware — callbacks fire in registration order around
`insert`, `update` and `delete`:

```python
@users.before('insert')
def _enrich(doc):                     # may mutate in place
    doc.setdefault('status', 'active')
    # raising aborts the operation

@users.after('update')
def _audit(doc): ...                  # observes the committed document
```

* `before_*` receive the payload and may substitute a new document;
  `after_*` observe only.
* An exception aborts the operation; work already committed earlier in
  the same call stays committed (python exception semantics).
* `clear()` does not fire delete hooks.

### Query cache

```python
db = UTinyDB('data.json', query_cache=True, cache_size=128)
db['users'].find({'role': 'admin'})   # cached (dict conditions only)
db.disable_query_cache(); db.enable_query_cache()
db.query_cache.hits, len(db.query_cache)
```

Invalidated automatically per collection after any insert/update/delete/
clear mutation. Results are deep-copied in and out. Only **dict**
conditions are cached (fluent `Query` has no stable key).

### Transactions

```python
with db.transaction() as tx:
    tx['users'].insert({'name': 'Charlie'})
# committed on clean exit, rolled back on exception
```

* Atomic commit: snapshot swap + one atomic file write (crash ⇒ old or
  new file, never torn).
* Write failure during commit → state restored + `TransactionError`.
* Nested `with db.transaction():` blocks join the outer transaction
  (only the outermost commits).

### Concurrency model

* **Threads**: all operations are serialized by an internal `RLock`
  (thread-safe). Transactions snapshot under that lock.
* **Processes**: **not supported by default.** Two processes writing the
  same file can lose data. Opt into an exclusive advisory lock:

  ```python
  db = UTinyDB('data.json', file_lock=True)   # second open → StorageError
  ```

  `db.changed_externally()` reports whether the file changed on disk
  since our last read/write; `db.reload()` picks up external edits.
* **Not ACID** — no durability beyond atomic writes, no isolation between
  concurrent transactions (last commit wins).

### CSV (RFC 4180)

RFC 4180 import/export (`utdb-csv` spec v1 — identical in all five
builds; shared binary fixtures in `../c/tests/fixtures/*.csv`).

```python
users.to_csv('u.csv')                       # UTF-8, CRLF, minimal quoting
users.to_csv_string(header=True, delimiter=',',
                    escape_formulas=False, bom=False)
users.from_csv('u.csv')                     # >= 0 rows, -1 = error (atomic)
users.from_csv_string(text, infer_types=True)
```

**Guarantees**

- Writing: CRLF endings, optional header, columns = union of fields with
  `_id` first, spaces are data (never trimmed), internal `"` doubled.
- Reading: CR/LF/CRLF, BOM ignored, blank lines skipped, last record may
  lack its terminator, **a quoted field is always a string** (`"007"`,
  `""`, `"30"`).
- Inference: empty → null, `true/false` → bool, integer without leading
  zero → int, fraction/exponent → float, else string. Scalar-lookalike
  strings are force-quoted at export so types survive the round trip.
- CSV injection (OWASP ASVS V1.2.10): `escape_formulas=True` prefixes `'`
  on strings starting with `= + - @ TAB CR LF`; numbers untouched.
- Import is atomic: any structural error returns `-1` and leaves the
  collection unchanged; `_id` kept when unique and in `[1, 2^31-1]`,
  otherwise auto-assigned.

**Limits**: no delimiter sniffing (pass the option), no `#` comments,
header row required at import, single-byte delimiter.

### JSON Lines (JSONL)

One JSON document per line (`utdb-jsonl` spec v1 — identical in all five
builds):

```python
users.to_jsonl('u.jsonl')
users.from_jsonl('u.jsonl', mode='upsert')   # merge | upsert | replace
db.import_from('backup.json', mode='replace')
```

Blank lines are skipped; an invalid JSON line aborts the whole import
with nothing applied. `import_from` parses the other file into a
temporary database: its `_meta` (indexes/version) is ignored, `replace`
drops every local table, rows keep their `_id`.

### Migrations

```python
db.version                       # current file version (int)

@UTinyDB.migration(1, 2)
def _v2(data):                   # data = dict of tables, mutate or return
    for doc in data.get('users', []):
        doc.setdefault('plan', 'free')

db.migrate(2)                    # applies the registered chain
# or one-shot:
db.migrate(3, lambda data: ...)
UTinyDB(path, auto_migrate=True) # migrate on open when chain is registered
```

---

## Ownership & performance (cheat sheet)

* `find()`/`get()`/`insert()` return **deep copies** — mutate freely.
* Internal document identity is only exposed to indexes; `update`
  preserves object identity so indexes stay valid.
* Complexities: `insert` O(1) amortized (O(k) with k unique indexes),
  `find` O(n × conditions) or O(index), `save` O(size), `reload` O(file).

## Tests

```bash
pytest tests/ -q     # 288 tests
```

Covers CRUD, fluent/dict queries, aggregates, CSV/JSONL, transactions,
hooks, indexes, schema/FK, migrations, storage/middlewares, file locking,
query cache, TinyDB compatibility and type semantics.

## When NOT to use

Big datasets, multi-process writers, ACID transactions, ad-hoc analytical
queries → use **SQLite**. UTinyDB targets small/medium configs,
prototypes, tests and tools that benefit from a human-readable JSON file.

## Licence

MIT
