# UTinyDB (C)

Lightweight JSON document database in C. Zero external dependencies beyond the U* ecosystem.

## Dependencies

- [UList](https://github.com/Ulib-opensource/ulist) — Dynamic arrays, string lists
- [UIO](https://github.com/Ulib-opensource/uio) — File I/O
- [uprintf](https://github.com/Ulib-opensource/uprintf) — Portable safe printf

## Quick Start

```c
#include "utinydb.h"

int main(void)
{
    UTinyDB *db = utinydb_open("data.json");
    UCollection *users = utinydb_collection(db, "users");

    // Insert
    UDoc *doc = udoc_new();
    udoc_set_str(doc, "name", "Alice");
    udoc_set_int(doc, "age", 25);
    udoc_set_str(doc, "role", "admin");
    ucol_insert(users, doc);
    udoc_free(doc);

    // Find by field
    UDoc *q = udoc_new();
    udoc_set_str(q, "role", "admin");
    UVec *results = ucol_find(users, q);
    ucol_foreach(results, user) {
        printf("%s (age %lld)\n",
               udoc_get_str(user, "name"),
               udoc_get_int(user, "age"));
    }
    uvec_free(results);
    udoc_free(q);

    utinydb_close(db);
    return 0;
}
```

The JSON file is always human-readable:

```json
{
  "users": [
    {"_id": 1, "name": "Alice", "age": 25, "role": "admin"}
  ]
}
```

## API

### Database

```c
UTinyDB *utinydb_open(const char *path);              // Open/create file
UTinyDB *utinydb_open_opts(path, pretty, auto_save);   // With options
UTinyDB *utinydb_memory(void);                         // In-memory only
void     utinydb_close(UTinyDB *db);                   // Save and free
void     utinydb_save(UTinyDB *db);                    // Manual save
void     utinydb_reload(UTinyDB *db);                  // Reload from file
int      utinydb_export(UTinyDB *db, const char *path); // Export to file
```

### Collections

```c
UCollection *utinydb_collection(UTinyDB *db, const char *name);
void         utinydb_drop(UTinyDB *db, const char *name);
int          utinydb_collection_count(UTinyDB *db);
```

### Documents (UDoc)

```c
UDoc       *udoc_new(void);
void        udoc_free(UDoc *doc);
UDoc       *udoc_clone(const UDoc *doc);

// Setters
udoc_set_str(doc, "name", "Alice");
udoc_set_int(doc, "age", 25);
udoc_set_dbl(doc, "score", 95.5);
udoc_set_bool(doc, "active", 1);
udoc_set_null(doc, "email");

// Getters (return default if missing)
const char *name = udoc_get_str(doc, "name");  // NULL if missing
long long   age  = udoc_get_int(doc, "age");   // 0 if missing
double      sc   = udoc_get_dbl(doc, "score"); // 0.0 if missing
int         act  = udoc_get_bool(doc, "active");

// Utilities
udoc_has(doc, "name");         // 1 or 0
udoc_id(doc);                  // _id value
udoc_field_count(doc);
udoc_remove_field(doc, "key");
```

### CRUD

```c
// Insert (doc is cloned internally)
UDoc *inserted = ucol_insert(col, doc);
ucol_insert_many(col, docs_array, count);

// Find
UDoc *ucol_get(col, id);                  // By _id
UDoc *ucol_find_one(col, query);          // First match
UVec *ucol_find(col, query);              // All matches (UVec of UDoc*)
UVec *ucol_find_all(col);                 // All docs
int   ucol_count(col);
int   ucol_exists(col, query);

// Update (merges data into matching docs)
ucol_update(col, query, data);
ucol_update_by_id(col, id, data);

// Delete
ucol_delete(col, query);
ucol_delete_by_id(col, id);
ucol_clear(col);
```

### Iterating Results

```c
UVec *results = ucol_find(col, query);
ucol_foreach(results, doc) {
    printf("%s\n", udoc_get_str(doc, "name"));
}
uvec_free(results);
```

### Aggregations

```c
ucol_min_int(col, "age");
ucol_max_int(col, "age");
ucol_avg(col, "age");
ucol_sum_int(col, "score");
```

## Build

```bash
make test           # Build + run tests
make test-asan      # AddressSanitizer + UBSan
make test-valgrind  # Memory leak check
make demo           # Build and run example
make clean
```

Adjust dependency paths in the Makefile (`ULIST_INC`, `UIO_INC`, `UPRINTF_INC`, etc.) to match your setup.

## Architecture

```
utinydb-c/
+-- include/
|   +-- utinydb.h          # Public API header
+-- src/
|   +-- utinydb.c          # Core: UDoc, UCollection, UTinyDB
|   +-- utinydb_json.c     # JSON parser/writer
+-- tests/
|   +-- utest.h            # Mini test framework
|   +-- test_main.c        # Test runner
|   +-- test_doc.c         # UDoc tests
|   +-- test_crud.c        # CRUD tests
|   +-- test_aggregation.c # Aggregation tests
|   +-- test_persistence.c # File I/O tests
+-- examples/
|   +-- demo.c             # Usage example
+-- Makefile
```

## Specs

| Feature | Status |
|---|---|
| C11, zero external deps (U* ecosystem only) | OK |
| JSON file storage (human-readable) | OK |
| CRUD (insert, find, update, delete) | OK |
| Query by field equality | OK |
| Auto-incrementing _id | OK |
| Multiple value types (string, int, double, bool, null) | OK |
| Auto-save mode | OK |
| File persistence via UIO | OK |
| Safe printf via uprintf | OK |
| Aggregations (min, max, avg, sum) | OK |
| In-memory mode (no file) | OK |
| Export/reload | OK |
| ucol_foreach iteration macro | OK |
| 31 tests passing | OK |

## Licence

MIT
