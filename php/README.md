# UTinyDB — PHP

Lightweight JSON document database in PHP 8.1+, same file format and API
vocabulary as the [Python](../python/), [C](../c/), [C++](../cpp/) and
[Java](../java/) builds. **Zero dependencies** — no Composer, no
extensions beyond the standard library.

```bash
cd php
make test      # run the suite (129 tests)
make demo      # runnable tour of the API
make bench     # micro-benchmark
make lint      # syntax-check every file
make clean
```

Documentation style: **PHPDoc DocBlocks** (one-sentence summary, blank
line, optional description, then `@param` / `@return` / `@throws` —
the phpDocumentor/Symfony convention: native types first, PHPDoc only
where it adds information). This README is the narrative reference:
error policy, ownership rules and per-feature guides.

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

- **PHP >= 8.1** (enums, `fsync()`, `str_contains()`, first-class
  callable syntax). Tested on PHP 8.5.
- No Composer / no packages. In sandboxes without a PHP binary the
  Makefile falls back to a PHP-wasm CLI
  (`npm install @php-wasm/cli` in `$HOME/phpwasm`).

## Quick Start

```php
<?php
require 'src/autoload.php';

use UtinyDB\Database;
use UtinyDB\Doc;
use UtinyDB\FindOptions;

$db = Database::open('data.json');          // null only if path unusable
$users = $db->collection('users');          // creates on first use

$alice = new Doc();
$alice->setStr('name', 'Alice');
$alice->setInt('age', 30);
$users->insert($alice);                     // clone + auto-increment _id

$q = new Doc();
$q->setStr('name', 'Alice');
$found = $users->findOne($q);

$adults = $users->findGt('age', 18.0);
$top = $users->find(new Doc(), (new FindOptions())->sortBy('age')->limit(10));

$db->close();                               // flush (also automatic on destruct)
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

```php
Database::open($path);                       // open/create file
Database::open($path, new OpenOptions()
        ->pretty(true)->autoSave(true)
        ->backup(false)->readOnly(false)
        ->maxFileBytes(256 << 20));
Database::memory();                          // in-memory only

$db->save();            // -> bool, never throws
$db->reload();          // -> bool, never throws
$db->exportTo('b.json');// -> bool
$db->compact();         // -> bool, canonical compact rewrite
$db->beginBatch();      // defer auto-save...
$db->endBatch();        // ...flush once at the end -> bool
$db->isDirty();         // unsaved changes pending?
$db->lastSaveOk();      // status of the last save/compact
$db->close();           // flush + release (idempotent; also on __destruct)
```

**Collections**

```php
$users = $db->collection('users');          // CREATES on first use
$users = $db->requireCollection('users');   // never creates, throws
                                            // OutOfBoundsException
$db->findCollection('users');               // ?Collection (null if absent)
$db->drop('users');
$db->collectionCount();
```

**Collection names** must match `[A-Za-z_][A-Za-z0-9_-]{0,63}` —
anything else makes `collection()` throw `InvalidArgumentException`;
the JSON parser rejects them as a parse error instead of throwing.
`_meta` is reserved for the file format.

### Error policy (one rule per situation)

| Situation | Behaviour |
|---|---|
| empty / `_meta` / invalid-charset collection name | throws `InvalidArgumentException` |
| `requireCollection()` on a missing name | throws `OutOfBoundsException` |
| `open()` — path unusable (directory, missing parent dir, unreadable, bigger than `maxFileBytes`) | returns `null` |
| `open()` — invalid **content** (bad JSON / bad version / bad `_id`) | loads as an **empty** database (best-effort, documented) |
| `save()` / `reload()` / `exportTo()` / `compact()` / `endBatch()` | `bool`, never throw (I/O error, disk full, permission denied, read-only refusal → `false`) |
| auto-save failure (incl. `__destruct`) | silent by design; check `save()` / `lastSaveOk()` in normal flow |
| Schema / FK violation on insert or update | throws `ConstraintError` (`\RuntimeException`) |

```php
use UtinyDB\ConstraintError;

try {
    $users->schema(['email' => ['type' => 'str', 'required' => true]]);
    $users->insert(new Doc());              // missing required email
} catch (ConstraintError $e) {
    // schema / FK violations share this type
}
```

### Documents (Doc)

```php
$doc = new Doc();

// Setters (_id writes ignored once the doc has a real id)
$doc->setStr('name', 'Alice');
$doc->setInt('age', 25);
$doc->setDbl('score', 95.5);
$doc->setBool('active', true);
$doc->setNull('email');

// Lenient getters (default when missing)
$doc->getStr('name');     // ?string (null if missing/wrong type)
$doc->getInt('age');      // int  (0 default; coerces float/bool)
$doc->getDbl('score');    // float (0.0 default; coerces int)
$doc->getBool('active');  // bool
$doc->getType('age');     // ValType enum

// Strict getters — nullable, no silent defaults
$doc->tryGetStr('name');  // ?string
$doc->tryGetInt('age');   // ?int   (strict: int field only)
$doc->tryGetDbl('score'); // ?float (strict: float field only)
$doc->tryGetBool('active');

// Utilities
$doc->has('name');
$doc->getId();            // immutable once assigned
$doc->fieldCount();
$doc->removeField('key'); // ignored for "_id" on docs with an id
$copy = $doc->copy();
$doc->fields();           // array copy (insertion order preserved)
```

### CRUD

```php
// Insert (doc is CLONED internally; one save for insertMany)
$stored = $users->insert($doc);
$ids = $users->insertMany($docs);           // list<int>

// Find — returns live handles (see ownership notes)
$users->get($id);                           // ?Doc
$users->findOne($query);                    // ?Doc
$users->find($query);                       // list<Doc>
$users->find($query, $opts);                // + sort/limit/offset
$users->findAll();
$users->count();
$users->exists($query);
$users->existsId($id);

// Simple comparisons — never throw; missing field / wrong type = no match
$users->findGt('age', 18.0);                // int AND float fields
$users->findGte('age', 18.0);
$users->findLt('age', 65.0);
$users->findLte('age', 65.0);
$users->findContains('name', 'ali');
$users->findHas('email');

// Update — merges data; "_id" in data is never applied
$n   = $users->update($query, $data);       // int: number updated
$ok  = $users->updateById($id, $data);      // bool: false if no such id

// Delete
$n   = $users->remove($query);              // int: number deleted
$ok  = $users->removeById($id);             // bool: false if no such id
$users->clear();

// Aggregations
$users->minInt('age'); $users->maxInt('age');
$users->avg('age');    $users->sumInt('age');
$users->distinct('role');
$users->groupBy('dept', $query, count: true);
```

**Ownership & mutation:** `find()` returns a fresh array of **live
handles** into the collection. Writing through a handle directly
bypasses `update()` and auto-save (documented escape hatch, same as
the C++/Java builds) — prefer `update()` for writes. Handles are
invalidated by `remove()`, `clear()`, `reload()`, `drop()`. The array
returned by `fields()` is a value copy (PHP semantics).

### Schema + foreign keys

Optional per-collection validation (python `schema.py` parity), off
by default — the spec **is** the python dict:

```php
$users->schema([
    'age'   => 'int',
    'name'  => ['type' => 'str', 'required' => true],
    'plan'  => ['type' => 'str', 'default' => 'free'],
    'role'  => ['in' => ['admin', 'user']],
    'score' => ['type' => ['int', 'float']],
    'age2'  => ['type' => 'int',
                'check' => fn($v) => $v >= 0 && $v <= 150],
]);
$players->foreignKey('team', 'teams', 'code');   // '_id' default
$fields = $users->schemaFields();
```

Rules (python `FieldRule`):

- `required` — missing/None value rejected on insert (default false).
- `default` — applied **on insert only** (never back-fills on
  update) and checked against the type at declaration.
- type — `bool` is **not** accepted for `int` fields; `int` **is**
  accepted for `float` fields (documented strictness).
- `in` — value must be one of the listed values.
- `check` — arbitrary predicate, must return true.

Foreign keys are validated on **insert/update only** — no cascade, no
referential repair on delete ("light FK"): a value must exist in
`refCollection.refField` (default `_id`); null/absent is allowed.

Schemas are **session-level**: they are not persisted in the file
format (reopening a database requires re-declaring them).

Violations throw `ConstraintError`.

### Hooks (before/after)

Per-collection middleware (`HookManager` python parity): callbacks
fire in registration order around `insert`, `update` and `remove`.

```php
$users->before('insert', function (Doc $d): ?Doc {
    $d->setStr('status', 'active');
    return null;                 // or a Doc to substitute it
});
$users->after('insert', function (Doc $d) { /* observe */ });
$users->beforeUpdateOps(function (array $ops) { /* read-only */ });
```

- `before('delete')` return value is discarded (python ignores it
  too) — in-place mutations still apply. `after_*` observe only.
- **Throwing from a hook aborts the operation**; work already
  committed earlier in the same call stays committed (python
  exceptions propagate the same way).
- The ops path (`updateOps`) runs `beforeUpdateOps` (read-only
  list) plus `afterUpdate` per document.
- `clear()` does not fire delete hooks (python's `clear()` either).

### Query cache

Optional LRU result cache (`QueryCache` python parity), off by
default.

```php
$cache = $db->enableQueryCache(128);  // < 1 throws
$h = $cache->hits(); $m = $cache->misses();
$n = $cache->size();
$db->disableQueryCache();            // keeps entries + counters
$cache->clear();
$db->invalidateCache('users');       // null = everything
```

`find(Doc)` / `find(Doc, FindOptions)` are cached; `findAll()` is
not.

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
in `_meta.indexes`** and rebuilt eagerly at open. Indexes are
*named* (python parity); the names are not part of the file format.

```php
$users = $db->collection('users');
$users->createIndex('by_email', ['email']);        // non-unique
$users->createUniqueIndex('by_email', ['email']);  // unique
$users->createIndex('by_city_age', ['city', 'age']);   // composite
$users->createIndex('by_views', ['counters.views']);   // dot path

$infos = $users->indexes();        // list<IndexInfo> (name, fields, unique)
$users->dropIndex('by_email');     // unknown = false

$q = new Doc();
$q->setStr('email', 'a@x');
$users->find($q);                  // accelerated automatically
```

Semantics (identical in Python / C / C++ / Java):

* **Key** = canonical tuple of the field values **in declaration
  order**; dot paths walk into nested objects; a missing field is a
  distinct sentinel (never equal to null). Numbers are canonical
  (`5` ≡ `5.0`) so int/double lookups match.
* **Unique**: a second document with the same key throws
  `UniqueError` — checked **before** the document is stored, so a
  failed insert never mutates the collection. Creating a unique index
  over data that already violates it throws and the index is **not
  stored**. `UniqueError extends ConstraintError` (python
  `UniqueError < ConstraintError`).
* Maintenance: insert checks unique first then appends; update
  rebuilds after commit; remove deletes the old key; `clear()` resets
  the whole index.
* **Persistence**: the writer emits `_meta.indexes` in the shared
  C/Java file shape (`{col: [{fields, unique}]}` — names are
  regenerated as `idx_N` at open); a restore violation makes
  `Database::open()` fall back to an **empty database** (documented
  policy, same as C++/Java).
* `find()`/`findOne()` use the index automatically when the condition
  covers the declared fields (single-field: exact key; composite:
  same field set — resolved in declaration order), then re-filter
  with the normal matcher.

### Atomic operations

MongoDB-style update operators (`ops.*` python parity), applied in
order; validation runs before anything is committed:

```php
use UtinyDB\Op;

$ops = [
    Op::set('role', 'admin'),
    Op::unset('temp'),
    Op::increment('score', 10),
    Op::push('tags', 'vip'),
    Op::renameField('name', 'full_name'),
];
$n = $users->updateOps($query, $ops);        // dot paths work
$ok = $users->updateByIdOps($id, $ops);
```

Available: `set`, `unset`, `increment`, `decrement`, `push`, `pull`,
`addToSet`, `min`, `max`, `toggle`, `currentTimestamp`, `removeField`,
`renameField` (13, one per language).

### Transactions

Snapshot semantics (python `db.transaction()`): `$db->begin()` shadows
the live collections, `$db->transaction(function ($tx) { ... })` runs a
block under that shadow and commits on success / rolls back on an
exception, `$db->inTransaction()` reports the state. A failed save rolls
back automatically and throws `TransactionError`.

```php
$db->begin();
$users = $db->collection('users');   // shadowed
/* ... mutations ... */
$db->transaction(function ($tx) { /* nested = no-op join */ });
```

* Nested begins are a **no-op join**; double finish throws
  `TransactionError('transaction already finished')`.
* `close()` with an unfinished outermost transaction **rolls back**.

### Migrations

The live file-format version is `$db->version` (writer emits it, parser
validates it, legacy files = 1). The registry is process-global:

```php
Database::registerMigration(1, 2, function (Database $d) { /* ... */ });
$v  = $db->migrate(2, function (Database $d) { ... });  // one-shot
$v2 = $db->migrate(3);                                  // chain walk
```

* Errors: downwards / missing link / bad step throw `MigrationError`
  (python messages preserved).
* `Database::clearMigrations()`; `Database::maxSupportedVersion()` =
  `max(FORMAT_VERSION, registry to)` (python V2DB analogue).
* `OpenOptions::autoMigrate` walks the chain at open; a bad step makes
  the open return `null` — python `auto_migrate=True`.

### Storage & codecs

* **File lock** — `OpenOptions::fileLock`: exclusive non-blocking
  `<path>.lock` held until close (python `file_lock=True`); a second
  opener throws `StorageError`.
* **Observability** — `$db->size()` (backing-file bytes) and
  `$db->changedExternally()` (freshness stamp refreshed on load/save/
  reload) — python `size()` / `changed_externally()`.
* **Codecs** — `OpenOptions::codec` + `passphrase`: `Codec::Gzip`
  (`UTDBZ1:` + base64(gzip)) or `Codec::Encrypt` (`UTDBE1:` +
  base64(nonce16 ∥ SHA-256-keystream XOR)) — byte-compatible with
  python. Plain files load with a codec configured; codecs are
  file-only (rejected with a custom storage).
* **Pluggable storage** — `Storage` interface (`load`/`save`/`stamp`),
  `Database::openStorage($storage, $opts)`; built-ins `FileStorage`
  (atomic writes = python `JSONStorage`) and `CachingStorage`
  (write-through cache = python `CachingMiddleware`) with
  `invalidate()`.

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
  `_id` field; `setInt('_id', ...)` on a document that already has an
  id is ignored.
- Writes are atomic: `tmp` file → `fflush` + `fsync` → `rename`. Optional
  `<file>.bak` keeps the previous version (`OpenOptions->backup`).
- Numbers: integers stay `int`, decimals stay `float` on both sides of
  a save/load round-trip (strict types everywhere).

## Concurrency

Single-threaded: no internal locking. Do not use one `Database` from
several threads (PHP's usual request model makes this a non-issue).
Multi-process access is NOT supported (last writer wins); saves are
atomic so a reader never sees a torn file.

## CSV (RFC 4180)

RFC 4180 import/export (`utdb-csv` spec v1 — identical in all five
builds; shared binary fixtures in `../c/tests/fixtures/*.csv`).

```php
$o = new CsvOptions();
$o->delimiter = ';'; $o->escapeFormulas = true; $o->bom = true;

$text = $c->toCsv($o);
$c->exportCsv('users.csv', $o);            // false on I/O error
$n = $c->fromCsv($text, $o);               // >= 0 rows, -1 = error (atomic)
$m = $c->importCsv('users.csv', $o);
```

**Guarantees** — UTF-8, CRLF endings, minimal quoting, optional header,
columns = union of fields with `_id` first, spaces are data. Reading
accepts CR/LF/CRLF, skips blank lines, ignores the UTF-8 BOM and keeps
the last record without terminator. **A quoted field is always a
string** (`"007"`, `""`, `"30"`); inference maps empty → null,
`true/false` → bool, integer without leading zero → int, fraction or
exponent → float, else string. `escapeFormulas` prefixes `'` on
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

```php
$ok = $users->toJsonl('users.jsonl');
$n  = $users->fromJsonl('users.jsonl', 'merge', true);
$rc = $db->importFrom('backup.json', 'replace');
```

- `$mode` is the python string: `'merge'` (skip existing `_id`),
  `'upsert'` (update by `_id`), `'replace'` (clear target first).
- `$preserveId` keeps a valid positive integer `_id` from the row
  (`nextId` bumped past it); anything else gets an auto id.
- Blank lines are skipped; an invalid JSON line aborts the whole
  import with nothing applied (`-1`). Missing file / invalid mode →
  `-1` / `false`.
- `Database::importFrom` parses the other file into a temporary
  in-memory database: its `_meta` is ignored, `'replace'` drops every
  local table, rows keep their `_id`.

## Benchmarks

```bash
make bench
```

Illustrative numbers — measured under **PHP-WASM** (this sandbox has
no native PHP binary), so native PHP will be significantly faster:

| Operation | Throughput (PHP-WASM) |
|---|---|
| `insert` 1k (auto-save off) | ~250 k docs/s |
| `insert` 10k (auto-save off) | ~100 k docs/s |
| `insertMany` (one save) | ~350 k docs/s |
| `find` (match on field) | ~6 ms/query (linear scan) |
| `save` (atomic, 10 k docs) | ~130 ms |
| `reload` (10 k docs) | slow under WASM I/O |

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
