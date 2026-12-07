# UTinyDB (C)

Lightweight JSON document database in C11. Zero external dependencies beyond
the U* ecosystem.

```bash
make test           # build + run the test suite (108 tests)
make test-asan      # AddressSanitizer + UBSan
make test-threaded  # thread-safety mode (UTINYDB_THREAD_SAFE)
make bench          # micro-benchmarks
make demo           # build and run the example
make shared         # build/libutinydb/shared/libutinydb.so
make install        # PREFIX=/usr/local (header + lib + pkg-config)
cmake -B build && cmake --build build && ctest --test-dir build
```

## Quick Start

```c
#include "utinydb.h"

int main(void)
{
    UTinyDB *db = utinydb_open("data.json");   /* NULL on invalid file */
    if (!db) {
        fprintf(stderr, "cannot open data.json\n");
        return 1;
    }

    UCollection *users = utinydb_collection(db, "users");

    /* Insert — the document is CLONED; the caller keeps its copy */
    UDoc *doc = udoc_new();
    udoc_set_str(doc, "name", "Alice");
    udoc_set_int(doc, "age", 25);
    udoc_set_str(doc, "role", "admin");
    ucol_insert(users, doc);
    udoc_free(doc);                            /* caller frees its doc */

    /* Find by field */
    UDoc *q = udoc_new();
    udoc_set_str(q, "role", "admin");
    UVec *results = ucol_find(users, q);
    ucol_foreach(results, user) {
        uprintf("%s (age %lld)\n",
                udoc_get_str(user, "name"),
                udoc_get_int(user, "age"));
    }
    uvec_free(results);                        /* free the VECTOR only */
    udoc_free(q);

    if (utinydb_close(db) != 1)                /* int: save status */
        return 1;
    return 0;
}
```

Advanced queries (operators + DNF groups):

```c
UQuery *q = uq_new();
uq_add_int(q, UQ_GTE, "age", 18);      /* AND ... */
uq_add_str(q, UQ_EQ,  "role", "admin");
uq_group(q);                           /* ... OR ... */
uq_add_int(q, UQ_LT,  "age", 10);

UVec *r = ucol_find_where(users, q);   /* internal pointers */
size_t n = ucol_count_where(users, q);
ucol_delete_where(users, q);

UQOpts o;
uq_opts_default(&o);
o.sort_field = "age";  o.sort_desc = 1;  o.limit = 10;
o.proj = (const char *[]){"name"};     o.proj_count = 1;
UResult *res = ucol_query(users, q, &o);   /* projection = owned clones */
/* sort is a total order (missing < bool < number < string < array <
 * object) with an _id tiebreak: deterministic across runs */
for (size_t i = 0; i < uresult_count(res); i++) { /* ... */ }
uresult_free(res);                     /* frees owned docs too */
uq_free(q);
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

## API summary

### Database

```c
UTinyDB *utinydb_open(path);                    /* NULL on invalid file */
UTinyDB *utinydb_open_opts(path, pretty, auto_save);
UTinyDB *utinydb_open_full(path, &opts);        /* backup/read_only/limits */
UTinyDB *utinydb_memory(void);
int      utinydb_close(db);                     /* 1 clean, 0 save failed */
int      utinydb_save(db);                      /* atomic: tmp+fsync+rename */
int      utinydb_reload(db);
int      utinydb_export(db, path);              /* never changes utinydb_path */
int      utinydb_save_as(db, path);             /* switches path on success */
const char *utinydb_path(db);                   /* NULL in-memory */
int      utinydb_is_memory(db);
int      utinydb_is_dirty(db);
void     utinydb_begin_batch(db);               /* defer auto-save */
int      utinydb_end_batch(db);                 /* one save if dirty */
int      utinydb_last_error(db);                /* UTinyDBErr, sticky */
void     utinydb_clear_error(db);
const char *utinydb_strerror(int code);
const char *utinydb_version(void);              /* "1.0.0" */
UTinyDBErr utinydb_validate_file(path);         /* typed check, no open */
void     utinydb_set_allocator(malloc, realloc, free);   /* global hooks */
```

`UTinyDBOptions`: `pretty`, `auto_save`, `backup_on_save` (keeps `path.bak`),
`read_only` (all disk writes refused with `UTINYDB_ERR_READONLY`),
`max_file_bytes` (default 256 MiB).

### Errors — never silent

```c
typedef enum {
    UTINYDB_OK, UTINYDB_ERR_NULL, UTINYDB_ERR_IO, UTINYDB_ERR_JSON,
    UTINYDB_ERR_INVALID, UTINYDB_ERR_VERSION, UTINYDB_ERR_MEMORY,
    UTINYDB_ERR_READONLY
} UTinyDBErr;
```

| Situation | Result |
|---|---|
| File missing / empty | valid empty database |
| Malformed JSON, trailing garbage, partial doc | `open` → NULL, `ERR_JSON` |
| `_meta.version` newer than build | `open` → NULL, `ERR_VERSION` |
| duplicate / non-positive / non-int `_id` | `open` → NULL, `ERR_INVALID` |
| `_id` missing in file | repaired (auto-assigned) |
| Collection name invalid or `_meta` | NULL + `ERR_INVALID` |
| Permission denied / disk full / mkdir missing | `0` + `ERR_IO` |
| Read-only database write | `0` + `ERR_READONLY` |
| NULL argument | graceful `0`/NULL + `ERR_NULL` |
| Allocation failure | message on stderr + `exit(1)` (documented) |

Return conventions: `1` success / `0` failure (or a count where documented);
`ucol_update_by_id` and `ucol_delete_by_id` return `1`/`0`/`-1`
(updated/absent/invalid args). `utinydb_last_error()` records the last
*failing* call and stays until `utinydb_clear_error()`.

### Collections

```c
UCollection *utinydb_collection(db, name);      /* creates on first use */
UCollection *utinydb_get_collection(db, name);  /* never creates */
int          utinydb_has_collection(db, name);
int          utinydb_collection_names(db, out, max);
int          utinydb_drop(db, name);            /* 1 existed, 0 absent */
size_t       utinydb_collection_count(db);
const char  *ucol_name(col);
UTinyDB     *ucol_database(col);
```

**Names**: non-empty, ≤ 64 chars, first char `[A-Za-z_]`, rest
`[A-Za-z0-9_-]`; `_meta` is reserved for the file-format section.

### Documents (UDoc)

```c
UDoc *udoc_new();  void udoc_free(doc);  UDoc *udoc_clone(doc);

/* setters: 1 ok / 0 invalid args; strings are deep-copied */
int udoc_set_str/strn/int/dbl/bool/null(doc, key, ...);
int udoc_set_object(doc, key, UDoc *owned);     /* takes ownership */
int udoc_set_array(doc,  key, UVec *owned);     /* UVec of UVal, ownership */

/* getters (lenient conversions — see policy below) */
const char *udoc_get_str(doc, key);   long long udoc_get_int(doc, key);
double      udoc_get_dbl(doc, key);   int       udoc_get_bool(doc, key);
UValType    udoc_get_type(doc, key);

/* strict (exact type) + defaulting variants */
int udoc_try_get_str/int/dbl/bool(doc, key, out);
const char *udoc_get_str_or(doc, key, def);
long long   udoc_get_int_or(doc, key, def);
double      udoc_get_dbl_or(doc, key, def);
int         udoc_get_bool_or(doc, key, def);
int         udoc_get_str_len(doc, key);         /* -1 if not a string */

int         udoc_has / udoc_contains_key(doc, key);
int         udoc_id(doc);  size_t udoc_field_count(doc);
int         udoc_remove_field(doc, key);        /* 1 removed */
int         udoc_rename_field(doc, old, new);   /* refuses overwrite */
void        udoc_clear(doc);  int udoc_reserve(doc, n);
const UField *udoc_field_at(doc, index);
int         udoc_equals(a, b);                  /* deep, order-insensitive */
int         udoc_matches(doc, query);           /* NULL/empty query = all */
```

**Conversion policy**: `get_dbl(int)` → `25.0`; `get_int(double)` truncates
toward zero (`25.9` → `25`); wrong/non-numeric type → `0`/`0.0`/`NULL`.
`try_get_*` require the exact type. Strings returned by getters are owned by
the doc and invalidated by any subsequent mutation.

### CRUD & results

```c
UDoc *ucol_insert(col, doc);                    /* CLONES, ignores user _id */
int   ucol_insert_many(col, docs[], count);     /* prealloc, one save */
UDoc *ucol_get(col, id);                        /* internal pointer */
const UDoc *ucol_get_const(col, id);
UDoc *ucol_find_one / UVec *ucol_find / ucol_find_all(col, query);
UVec *ucol_find_clone(col, query);              /* caller owns the clones */
void  uvec_free_clone(vec);
size_t ucol_count(col);  int ucol_is_empty(col);
int   ucol_exists(col, q);  int ucol_exists_id(col, id);
int   ucol_next_id(col);                        /* inspection */
UDoc *ucol_first(col);  UDoc *ucol_last(col);
int   ucol_update(col, query, data);            /* _id never modified */
int   ucol_update_by_id(col, id, data);         /* 1 / 0 / -1 */
int   ucol_delete(col, query);  int ucol_delete_by_id(col, id);
int   ucol_clear(col);                          /* 1 if docs removed */

/* non-macro iteration helpers */
size_t uvec_count(vec);  UDoc *uvec_get_doc(vec, i);
```

### Aggregations

```c
/* legacy: 0 when there is no data (ambiguous) */
long long ucol_min_int/max_int/sum_int(col, field);  double ucol_avg(...);
/* exact: 1 = at least one numeric value contributed, 0 = none (*out = 0) */
int ucol_min_int_out/max_int_out/sum_int_out(col, field, long long *out);
int ucol_avg_out(col, field, double *out);
size_t ucol_count_field(col, field);           /* docs where field exists */
```

Missing and non-numeric values are skipped; empty collection → `*_out`
returns 0. Mixed int/double are summed/averaged as doubles.

### Nested values

`UVal` supports `UTDB_OBJECT` (a child `UDoc`) and `UTDB_ARRAY` (a `UVec`
of `UVal`) — stored and round-tripped faithfully, including cross-language
files. Queries stay top-level (documented): no dot-paths into nested values.

## Ownership table

| Function | Returns | Owner | Free with |
|---|---|---|---|
| `udoc_new` | `UDoc *` | caller | `udoc_free` |
| `udoc_clone` | `UDoc *` | caller | `udoc_free` |
| `ucol_insert` | `UDoc *` (clone) | **collection** | do NOT free |
| `ucol_get/find*` | `UDoc *` | **collection** | do NOT free |
| `ucol_find*` | `UVec *` | caller | `uvec_free` (docs stay) |
| `ucol_find_clone` | `UVec *` of clones | caller | `uvec_free_clone` |
| `utinydb_collection` | `UCollection *` | **database** | do NOT free |
| `uq_new` | `UQuery *` | caller | `uq_free` |
| `ucol_query` | `UResult *` | caller | `uresult_free` |
| `uval_str` etc. | `UVal` by value | caller | `uval_free` |
| `udoc_set_object/array` | — | doc after success | — |

**Invalidation**: `UDoc *` internal pointers are invalidated by
`ucol_delete*`, `ucol_clear`, `ucol_reload`/`utinydb_reload`,
`utinydb_drop` and `utinydb_close`. Strings from `udoc_get_str` are
invalidated by any mutation of that document. `UCollection *` is invalidated
by `utinydb_drop`/`utinydb_close`. `utinydb_path()` is invalidated by
`save_as`/`close`.

## Complexity

| Operation | Time | Memory |
|---|---|---|
| `udoc_set_*` | O(fields) lookup (≤ small const) | amortised O(1) |
| `ucol_insert` | O(1) amortised (+ clone O(doc)) | +1 doc copy |
| `ucol_insert_many` | O(n) + one save at the end | preallocated |
| `ucol_find` | O(docs × query fields) linear scan | O(matches) |
| `ucol_query` sort | O(m log m) for m matches | O(m) |
| `ucol_update/delete` | O(docs × query fields) | in place |
| `utinydb_save` | O(file size), atomic | one JSON buffer |
| `utinydb_reload` | O(file size) | one JSON buffer |

No indexes in v1 — see Roadmap.

## File format

```json
{
  "_meta": { "version": 1 },
  "<collection>": [ {"_id": 1, ...}, ... ]
}
```

* Root is always an object; each collection is always an array of objects.
* `_meta` is reserved (`utinydb_collection(db, "_meta")` → NULL).
* `_id`: positive int32, unique per collection; missing → repaired at load;
  duplicate/non-int/≤0 → load fails. `next_id = max(_id) + 1`.
* On disk values: null/bool/int/double/string + nested object/array.
  Strings: standard JSON escapes + `\uXXXX` (BMP, surrogate pairs → UTF-8).
* **Version compatibility**: files without `_meta` load as v1; unknown
  `_meta` members are ignored; a *newer* `version` is rejected
  (`ERR_VERSION`). Files written by any of the three UTinyDB
  implementations are mutually readable.

## Concurrency

**Single-threaded by default**: no internal locking; concurrent use from
several threads can corrupt data.

```bash
make test-threaded          # builds with -DUTINYDB_THREAD_SAFE -pthread
```

With `UTINYDB_THREAD_SAFE` (POSIX), every database/collection operation is
serialized by a *recursive* mutex (one per database): inserts, finds,
saves, batches. Notes:

* Returned `UDoc *` pointers are valid until the *next* operation on the
  same database — synchronize externally before dereferencing them while
  other threads run (item: "définir si les pointeurs restent valides").
* Multi-process access is **not supported**: no file lock. Two processes
  writing the same file can lose data (use Python's `file_lock` variant or
  an external lock). The atomic save guarantees readers see a *complete*
  old or new file, never a torn one.
* Windows: `UTINYDB_THREAD_SAFE` is POSIX-only in v1 (documented
  limitation; `_WIN32` save path uses `_commit` + overwrite-rename).

## Failure model / invariants

* **OOM**: `exit(1)` with a stderr message — a tiny DB cannot usefully
  continue without memory. Plug `utinydb_set_allocator()` to use arenas/pools
  (tested: hooks are used for every owned allocation; a failing allocator
  exits with code 1 in a child process).
* **Crash during save**: `path.tmp` may remain; `path` is always the old or
  the new complete file (atomic rename). Leftover `.tmp` is overwritten on
  the next save.
* **Failed reload**: database is emptied + `last_error` set (predictable
  state, never a half-loaded mix).
* **Invariants** (verified by `test_invariants_through_lifecycle` after
  every operation): unique collection names; every `_id ≥ 1` and unique per
  collection; `next_id > max(_id)`; `count ≤ capacity`; the `_id` field
  mirrors `doc->_id`; `dirty == 0` right after open/save/reload.

## Build & integration

| Target | Purpose |
|---|---|
| `make build` / `debug` | static `build/libutinydb.a` (release/debug) |
| `make test` | 108 tests, `-Werror -Wall -Wextra -Wpedantic -Wconversion` |
| `make test-asan` | ASan + UBSan |
| `make test-threaded` | `UTINYDB_THREAD_SAFE` suite |
| `make test-valgrind` | requires `valgrind` installed |
| `make bench` | `examples/bench.c` (100/1k/10k, save/reload, find) |
| `make demo` | runnable example |
| `make shared` | `build/shared/libutinydb.so` |
| `make install PREFIX=…` | header + lib + `utinydb.pc` (pkg-config) |
| `make analyze` | clang static analyzer (`scan-build`) |
| CMake | `cmake -B build && cmake --build build && ctest --test-dir build` |

Integration: link `-lutinydb` (static or shared), add `include/` plus the
U* dependency include dirs (or use `pkg-config --cflags --libs utinydb` after
`make install`). The Makefile dependencies live in the parent directory
(`../../ulist`, `../../uio`, `../../uprintf`) — adjust `*_INC`/`*_SRC` or
pass `-DUTINYDB_DEPS_ROOT=…` to CMake.

**Toolchains**: gcc (primary, `-Werror` in CI), clang via `make analyze`
(clang not available in this sandbox — code is standard C11).
**Portability**: Linux tested; macOS should work (POSIX paths);
Windows compiles conceptually (`_WIN32` branches for `_commit`/rename) but
is untested — UTF-8 paths on Windows are a documented limitation.
`%lld` printing goes through uprintf (portable). CRLF files are accepted.

## When NOT to use

Big datasets, multi-process writers, ACID transactions, ad-hoc analytical
queries → use **SQLite**. UTinyDB is **not ACID**: commits are atomic at the
*file* level (you get a complete old or new file), but there is no
rollback of in-memory mutations and no isolation between writers. UTinyDB targets small/medium configs, prototypes,
tests and tools that benefit from a human-readable JSON file. Recommended
limits: ≤ ~100k documents, ≤ ~50 MB file (hard guard: 256 MB by default).

## CSV (RFC 4180)

RFC 4180 import/export (`utdb-csv` spec v1 — identical in all five
builds; shared binary fixtures in `tests/fixtures/*.csv`).

```c
UtCsvOptions o;
utinydb_csv_options_default(&o);
o.delimiter = ";"; o.escape_formulas = 1; o.bom = 1;

char *text = ucol_to_csv(col, &o);        /* caller frees            */
ucol_export_csv(col, "users.csv", &o);    /* 1 = ok, 0 = failure     */
int n = ucol_from_csv(col, text, &o);     /* >= 0 rows, -1 = error   */
int m = ucol_import_csv(col, "users.csv", &o); /* atomic             */
free(text);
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
values in `[1, INT_MAX]` are preserved.

**Limits**: no delimiter sniffing, no `#` comments, header required at
import, single-byte delimiter.

## Roadmap / deliberately deferred (TDL items)

| Item | Decision |
|---|---|
| Field indexes (TDL 171–179) | **Deferred**: linear scan documented; "ne pas ajouter d'index trop tôt si la lib vise tiny" — indexes need reload reconstruction + maintenance, planned for v2. |
| Real transactions (TDL 182–187) | **Not in v1**: batch mode instead (pause/resume auto-save); rollback would need a snapshot/WAL — "pour v1, documenter no transactions". Atomic *file* writes already prevent torn files. |
| Meson build (TDL 282) | Skipped: the U* ecosystem uses Make (+ CMake here); "seulement si ton écosystème l'utilise". |
| Valgrind (TDL 201/311) | Target exists (`make test-valgrind`); valgrind is not installed in this sandbox — ASan+UBSan cover the same ground. |
| macOS / Windows CI (TDL 265–267) | Not runnable here; code paths documented above. |
| Fuzzer (TDL 219) | Deterministic mutation fuzz (300 iterations, seeded) + 50-entry malformed corpus in-suite; continuous fuzzing (libFuzzer) is future work. |

## Changelog

* **1.0.0** — first release: typed errors (`UTinyDBErr` + `last_error` +
  `strerror`), atomic saves (tmp+fsync+rename), versioned `_meta` format
  (cross-language with Python/C++), strict parser (depth/size limits,
  `\uXXXX` + surrogates, trailing-garbage rejection), `_id` policy
  (repair/protect/validate), query engine (10 operators, DNF groups,
  sort/limit/offset/projection via `UResult`), nested object/array values,
  batch mode + dirty tracking, backup/read-only/save-as options, custom
  allocator hooks, compile-time thread safety, `utinydb_validate_file`,
  aggregation `_out` variants, size_t counts, const-correct API, opaque
  types, 108 tests (incl. ASan, threaded, fuzz, fixtures, invariants),
  benchmarks, pkg-config/CMake/shared/install.

## Specs

| Feature | Status |
|---|---|
| C11, `-Wall -Wextra -Wpedantic -Wconversion -Werror` | OK |
| Static + shared + CMake + pkg-config + install | OK |
| Atomic persistence, backup, read-only, batch | OK |
| Versioned format `_meta`, cross-language | OK |
| Typed errors, `last_error`, `validate_file` | OK |
| Query operators + DNF + sort/limit/offset/proj | OK |
| Nested objects/arrays, Unicode `\uXXXX` | OK |
| `_id` policy (repair, immutable, validated) | OK |
| Custom allocator + documented OOM model | OK |
| `UTINYDB_THREAD_SAFE` + threaded tests | OK |
| 96 tests passing (incl. ASan/UBSan) | OK |

## Licence

MIT
