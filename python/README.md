# UTinyDB (Python)

JSON document database with SQL support — zero dependency, Python >= 3.10.

```bash
pip install -e . && pytest tests/ -q
```

## Quick start

```python
from utinydb import UTinyDB, Query, where

db = UTinyDB('data.json')
users = db['users']                    # or db.table('users')
users.insert({'name': 'Alice', 'age': 25, 'role': 'admin'})

users.find({'role': 'admin'})                          # dict
users.find(where('age') >= 18, order_by='-age')        # fluent
db.sql("SELECT name FROM users WHERE age > 20")        # SQL
db.explain("SELECT * FROM users WHERE age = 25")       # plan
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

## SQL dialect support

`db.sql()`, `db.sql_one()`, `db.sql_exec()`, `db.explain()`.

| SQL feature | Support |
|---|---|
| `SELECT *` / columns / aliases (`AS`) | oui |
| `WHERE` (`=`, `!=`, `<`, `>`, `<=`, `>=`) | oui |
| `AND` / `OR` / `NOT` | oui |
| Arithmetic `+ - * /`, parentheses | oui |
| `CASE WHEN ... THEN ... [ELSE ...] END` (searched + simple) | oui |
| `IN`, `BETWEEN`, `LIKE`, `IS [NOT] NULL`, `EXISTS` | oui |
| Parameters `?` and `:name` (injection-safe) | oui |
| `JOIN` (inner) / `LEFT JOIN` | oui |
| `GROUP BY` / `HAVING` / aggregates `COUNT SUM AVG MIN MAX` | oui |
| `DISTINCT`, `ORDER BY`, `LIMIT`, `OFFSET` | oui |
| `UNION` / `UNION ALL` | oui |
| Sub-queries (`IN (SELECT …)`, `EXISTS (SELECT …)`, scalar) | oui |
| `INSERT INTO … VALUES`, `UPDATE … SET`, `DELETE FROM` | oui |
| `EXPLAIN <statement>` (plan, no execution) | oui |
| Nested columns `address.city` (select, where, update) | oui |
| Index-aware scan (equality on an indexed field) | oui |
| Query cost limit (`max_query_rows`) | oui (opt-in) |
| `RIGHT/FULL JOIN` | non |
| `CASE` in `ORDER BY` | non |
| Window functions, CTE `WITH` | non |
| Correlated sub-queries | non (uncorrelated only) |
| `CREATE/DROP TABLE`, DDL | non (collections are API-level) |

Join strategy: left-deep **nested loop**, order as written. The planner uses a
single-field or composite index for top-level `AND` equalities on the base
table; everything else falls back to a full scan (documented complexity:
`find` = O(n × conditions), `save` = O(size)).

```python
db.explain("SELECT * FROM users WHERE age = 25")
# [{'operation': 'SCAN', 'table': 'users', 'index': 'age',
#   'type': 'index lookup'}, {'operation': 'FILTER', 'detail': 'WHERE'}]
```

**SQL safety** — statements never execute Python code (no `eval`/`exec`, tests
enforce it). User input must go through `?` / `:name` parameters; error
messages are `SQLError` with token positions. Set `max_query_rows=N` to abort
statements that would examine more than N rows.

---

## File format

Human-readable JSON, identical across the Python/C/C++ implementations:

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
* **`_meta.version`** — file format version (`UTinyDB.FORMAT_VERSION`, currently
  1). Files with a *newer* version are rejected with `SerializationError`;
  older files (no `_meta`) load as version 1.
* **`_meta.indexes`** — index declarations are persisted and rebuilt at open
  (unique indexes are re-verified; a hand-edited file violating uniqueness
  raises `UniqueError` at open time).
* **Special type encodings** — one-key markers decoded on load:

  | Python type | On disk |
  |---|---|
  | `datetime` | `{"$datetime": "2026-03-02T14:30:15"}` |
  | `date` / `time` | `{"$date": "…"}` / `{"$time": "…"}` |
  | `bytes` | `{"$bytes": "<base64>"}` |
  | `set` | `{"$set": [...]}` (sorted) |
  | `Decimal` | `{"$decimal": "19.99"}` |

* **Compatibility** — unknown `_meta` members are ignored; a v1 file written
  by any of the three implementations loads in the others.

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

### Import / export

```python
db.export_to('backup.json')                # full dump incl. _meta
db.import_from('backup.json', mode='merge')  # merge | upsert | replace
blob = db.dumps(); db2.loads(blob)          # in-memory round-trip

users.to_jsonl('u.jsonl'); users.from_jsonl('u.jsonl', mode='upsert')
users.to_csv('u.csv', encoding='utf-8'); users.from_csv('u.csv')
users.to_list(); users.from_list([...])
```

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
  lack its terminator, **a quoted field is always a string** (`"007`,
  `""`, `"30"`).
- Inference: empty → null, `true/false` → bool, integer without leading
  zero → int, fraction/exponent → float, else string. Scalar-lookalike
  strings are force-quoted at export so types survive the round trip.
- CSV injection (OWASP ASVS V1.2.10): `escape_formulas=True` prefixes
  `'` on strings starting with `= + - @ TAB CR LF`; numbers untouched.
- Import is atomic: any structural error returns `-1` and leaves the
  collection unchanged; `_id` kept when unique and in `[1, 2^31-1]`,
  otherwise auto-assigned.

**Limits**: no delimiter sniffing (pass the option), no `#` comments,
header row required at import, single-byte delimiter.

---

## `_id` policy (doc IDs)

* `_id` is a **positive integer**, unique per collection — it *is* the TinyDB
  `doc_id` (`db.get(doc_id)`).
* User-supplied `_id` on `insert` is **ignored** (auto-increment wins).
* `_id` is **immutable**: any update touching it raises `QueryError`
  (SQL: `SQLError`).
* At load: missing `_id` → repaired (auto-assigned); duplicate or
  non-positive `_id` → `SerializationError`.
* `next_id = max(_id) + 1` is recomputed at open/reload; within a session
  deleted ids are never reused.

---

## Type semantics (documented)

* **Equality** follows Python `==`: `1 == True`, `1 == 1.0` match; `'1' != 1`.
* **Ordering never raises.** Sort order is a total order across types:
  missing/`None` < numbers/bools < strings < datetimes < bytes < lists <
  dicts < other. Mixed-type SQL comparisons that would raise `TypeError`
  simply do not match.
* **datetimes**: naive and aware values never compare across kinds
  (queries return no match instead of raising); sorting compares ISO strings.
* **bytes** round-trip via base64; `Decimal` keeps exactness.

---

## Concurrency model

* **Threads**: all operations are serialized by an internal `RLock`
  (thread-safe). Transactions snapshot under that lock.
* **Processes**: **not supported by default.** Two processes writing the same
  file can lose data. Opt into an exclusive advisory lock:

  ```python
  db = UTinyDB('data.json', file_lock=True)   # second open → StorageError
  ```

  `db.changed_externally()` reports whether the file changed on disk since
  our last read/write; `db.reload()` picks up external edits.
* **Not ACID** — no durability beyond atomic writes, no isolation between
  concurrent transactions (last commit wins).

### Transactions

```python
with db.transaction() as tx:
    tx['users'].insert({'name': 'Charlie'})
# committed on clean exit, rolled back on exception
```

* Atomic commit: snapshot swap + one atomic file write (crash ⇒ old or new
  file, never torn).
* Write failure during commit → state restored + `TransactionError`.
* Nested `with db.transaction():` blocks join the outer transaction
  (only the outermost commits).

---

## Storage backends & middlewares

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

## Schema & constraints

```python
users.schema({
    'email': {'type': str, 'required': True},
    'age':   {'type': int, 'check': lambda v: 0 <= v <= 150},
    'role':  {'in': ['admin', 'user'], 'default': 'user'},
})
users.foreign_key('team_id', 'teams')          # light FK, refs teams._id

users.insert({'email': 'a@b.c'})               # → ConstraintError if invalid
```

* unique → `create_unique_index()` (persisted, verified at reload)
* required / type / default / check / `in` → `schema()`
* foreign keys → `foreign_key()` (validated on insert/update, no cascade)
* Schemas are session-level (not persisted); a rejected update never leaves a
  half-modified document.

---

## Atomic operations

```python
from utinydb import ops

users.update({'name': 'Alice'}, [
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

## Query cache

```python
db = UTinyDB('data.json', query_cache=True, cache_size=128)
db['users'].find({'role': 'admin'})   # cached (dict conditions only)
db.disable_query_cache(); db.enable_query_cache()
db.query_cache.hits, len(db.query_cache)
```

Invalidated automatically per collection after any insert/update/delete/
clear/SQL mutation. Results are deep-copied in and out.

---

## Errors

```
UTinyDBError                 base class — catch this to cover everything
├── QueryError               bad condition/update, immutable _id, bad name
├── SQLError                 SQL parse/execution
├── TransactionError         commit/rollback failure
├── ConstraintError          schema / FK / unique violation
│   └── UniqueError          duplicate on unique index
├── StorageError             I/O, lock, backend failure
└── SerializationError       malformed JSON / bad file format / bad _id
```

## Ownership & performance (cheat sheet)

* `find()`/`get()`/`insert()` return **deep copies** — mutate freely.
* Internal document identity is only exposed to indexes; `update` preserves
  object identity so indexes stay valid.
* Complexities: `insert` O(1) amortized (O(k) with k unique indexes),
  `find` O(n × conditions) or O(index), `save` O(size), `reload` O(file).

## When NOT to use

Big datasets, multi-process writers, ACID transactions, ad-hoc analytical
queries → use **SQLite**. UTinyDB targets small/medium configs, prototypes,
tests and tools that benefit from a human-readable JSON file.

## Tests

```bash
pytest tests/ -q     # 391 tests
```

Covers CRUD, fluent/dict/SQL queries, joins, aggregates, transactions,
hooks, indexes, schema/FK, migrations, storage/middlewares, file locking,
query cache, EXPLAIN/planner, TinyDB compatibility and type semantics.

## Licence

MIT
