/*
 * UTinyDB — Universal TinyDB (C)
 * Lightweight JSON document database
 *
 * Depends on: UList (ulist.h), UIO (uio.h), uprintf (uprintf.h)
 *
 * Usage:
 *   #include "utinydb.h"
 *
 *   UTinyDB *db = utinydb_open("data.json");     // NULL on invalid file
 *   if (!db) { fprintf(stderr, "open: %s\n", utinydb_strerror(...)); }
 *
 *   UCollection *users = utinydb_collection(db, "users");
 *
 *   UDoc *doc = udoc_new();
 *   udoc_set_str(doc, "name", "Alice");
 *   udoc_set_int(doc, "age", 25);
 *   ucol_insert(users, doc);   // clones the document
 *   udoc_free(doc);            // caller keeps ownership of its UDoc
 *
 *   utinydb_close(db);         // int: 1 = saved/clean, 0 = save failed
 *
 * ============================================================
 * Conventions (preconditions / postconditions / NULL policy)
 * ============================================================
 *
 * - Unless documented otherwise, every function TOLERATES NULL arguments:
 *   it fails gracefully (returns 0 / NULL / an error code) and sets
 *   utinydb_last_error(db) to UTINYDB_ERR_NULL when a database handle is
 *   available. No function crashes on NULL input.
 * - Functions returning int use 1 = success, 0 = failure (or a count where
 *   documented). Functions returning pointers return NULL on failure.
 * - After any failure the previous state of the object is preserved
 *   (no partial mutation).
 * - Ownership summary:
 *     udoc_new()            -> caller owns; must udoc_free()
 *     ucol_insert()         -> CLONES the doc; caller still owns its doc
 *     ucol_get/find*()      -> INTERNAL pointers; do NOT free them;
 *                              invalidated by reload()/delete/clear/drop
 *     ucol_find() UVec*     -> caller must uvec_free() the vector only
 *     ucol_find_clone()     -> caller owns both vector and docs
 *     utinydb_collection()  -> INTERNAL pointer; do NOT free
 * - Complexity (time):  insert O(1) amortized, find O(n × conditions),
 *   save O(size), reload O(file size), sort O(m log m) for m matches.
 * - Complexity (memory): one copy of the database in RAM, plus O(results)
 *   for find vectors.
 *
 * ============================================================
 * Concurrency
 * ============================================================
 * Single-threaded by default: no internal locking. Compile with
 * -DUTINYDB_THREAD_SAFE (POSIX) to serialize all database/collection
 * operations with a recursive mutex. Multi-process access is NOT
 * supported (see README).
 *
 * ============================================================
 * Failure model
 * ============================================================
 * - Allocation failure: the process prints a message to stderr and exits
 *   (exit(1)). A custom allocator can be plugged via
 *   utinydb_set_allocator() (e.g. arena allocators that never fail).
 * - I/O failure: reported through return codes + utinydb_last_error().
 * - Corrupt/newer files: utinydb_open() returns NULL; reload() returns 0
 *   and leaves the database empty.
 */

#ifndef UTINYDB_H
#define UTINYDB_H

/* Feature-test macros — must precede every system header so that
 * POSIX functions used by the atomic writer (fileno, fsync) are visible
 * under -std=c11. */
#ifndef _WIN32
  #if !defined(_POSIX_C_SOURCE) || _POSIX_C_SOURCE < 200809L
    #undef _POSIX_C_SOURCE
    #define _POSIX_C_SOURCE 200809L
  #endif
#endif

#include <stdlib.h>
#include <string.h>
#include <stdio.h>

/* Dependencies */
#include "ulist.h"
#include "uio.h"
#include "uprintf.h"

/* ============================================================
 * Version / DLL export
 * ============================================================ */

#define UTINYDB_VERSION_MAJOR 1
#define UTINYDB_VERSION_MINOR 0
#define UTINYDB_VERSION_PATCH 0
#define UTINYDB_VERSION_STRING "1.0.0"

/* Compile-time configuration:
 *   UTINYDB_THREAD_SAFE   — POSIX recursive-mutex locking (see header top)
 *   UTINYDB_STATIC        — no dllimport/dllexport decorations
 *   UTINYDB_BUILD_SHARED  — building the shared library (Windows)
 *   UTINYDB_USE_SHARED    — consuming the shared library (Windows)      */

#ifndef UTINYDB_API
#  if defined(_WIN32) && !defined(UTINYDB_STATIC)
#    if defined(UTINYDB_BUILD_SHARED)
#      define UTINYDB_API __declspec(dllexport)
#    elif defined(UTINYDB_USE_SHARED)
#      define UTINYDB_API __declspec(dllimport)
#    else
#      define UTINYDB_API
#    endif
#  else
#    define UTINYDB_API
#  endif
#endif

/* File format version written/understood by this build */
#define UTINYDB_FORMAT_VERSION 1

/* Default limits (overridable via UTinyDBOptions) */
#define UTINYDB_DEFAULT_MAX_FILE_BYTES (256LL * 1024 * 1024)  /* 256 MiB */
#define UTINYDB_MAX_JSON_DEPTH 64

/* ============================================================
 * Value types
 * ============================================================ */

typedef enum {
    UTDB_NULL = 0,
    UTDB_BOOL,
    UTDB_INT,
    UTDB_DOUBLE,
    UTDB_STRING,
    UTDB_OBJECT,   /* nested object — stored as UDoc*  */
    UTDB_ARRAY     /* nested array  — stored as UVec* of UVal */
} UValType;

typedef struct UDoc UDoc;         /* opaque — see udoc_* API */
typedef struct UCollection UCollection;   /* opaque — see ucol_* API */
typedef struct UTinyDB UTinyDB;           /* opaque — see utinydb_* API */

typedef struct {
    UValType type;
    union {
        int       bool_val;
        long long int_val;
        double    dbl_val;
        char     *str_val;    /* owned by the containing field/element   */
        UDoc     *obj_val;    /* owned (UTDB_OBJECT)                     */
        UVec     *arr_val;    /* owned, elements are UVal (UTDB_ARRAY)   */
    };
} UVal;

typedef struct {
    char *key;      /* owned by the containing UDoc */
    UVal  value;
} UField;

/* UVal constructors — each RETURNS an owned value (deep copy where needed).
 * After uvec_add(array, &v) the ARRAY owns the value: do not uval_free(&v). */
UTINYDB_API UVal  uval_null(void);
UTINYDB_API UVal  uval_bool(int b);
UTINYDB_API UVal  uval_int(long long i);
UTINYDB_API UVal  uval_dbl(double d);
UTINYDB_API UVal  uval_str(const char *s);          /* copies s */
UTINYDB_API UVal  uval_object(UDoc *owned);         /* MOVES ownership */
UTINYDB_API UVal  uval_array(UVec *owned);          /* MOVES ownership */
UTINYDB_API void  uval_free(UVal *v);               /* deep free, NULL ok */
UTINYDB_API UVal  uval_clone(const UVal *v);        /* deep copy */
UTINYDB_API int   uval_eq(const UVal *a, const UVal *b); /* NULL-safe */

/* ============================================================
 * Errors — typed codes, never fail silently
 * ============================================================ */

typedef enum {
    UTINYDB_OK          = 0,  /* success */
    UTINYDB_ERR_NULL    = 1,  /* NULL argument */
    UTINYDB_ERR_IO      = 2,  /* permission denied / disk full / cannot create */
    UTINYDB_ERR_JSON    = 3,  /* malformed JSON */
    UTINYDB_ERR_INVALID = 4,  /* invalid document/_id/name in file */
    UTINYDB_ERR_VERSION = 5,  /* file format version newer than this build */
    UTINYDB_ERR_MEMORY  = 6,  /* allocation failure (fatal: process exits) */
    UTINYDB_ERR_READONLY= 7   /* database opened read-only, write refused */
} UTinyDBErr;

/* Human-readable text for an error code (never NULL) */
UTINYDB_API const char *utinydb_strerror(int code);

/* Library version, e.g. "1.0.0" (static string) */
UTINYDB_API const char *utinydb_version(void);

/* ============================================================
 * UDoc — Document (flat key/value + nested object/array values)
 * ============================================================ */

/* Creation / Destruction */
UTINYDB_API UDoc  *udoc_new(void);
UTINYDB_API void   udoc_free(UDoc *doc);            /* NULL ok */
UTINYDB_API UDoc  *udoc_clone(const UDoc *doc);     /* NULL in -> NULL */

/* Setters — return 1 on success, 0 on invalid args (NULL doc/key).
 * Allocation failure is fatal (see failure model).
 * udoc_set_str(doc, key, NULL) stores a JSON null (not an empty string).
 * Strings are deep-copied; the caller keeps ownership of its buffers. */
UTINYDB_API int udoc_set_str(UDoc *doc, const char *key, const char *val);
UTINYDB_API int udoc_set_strn(UDoc *doc, const char *key, const char *val, size_t len);
UTINYDB_API int udoc_set_int(UDoc *doc, const char *key, long long val);
UTINYDB_API int udoc_set_dbl(UDoc *doc, const char *key, double val);
UTINYDB_API int udoc_set_bool(UDoc *doc, const char *key, int val);
UTINYDB_API int udoc_set_null(UDoc *doc, const char *key);
/* Nested values — take ownership of the child on success (the child must
 * not be freed by the caller afterwards); on failure ownership is kept
 * by the caller. */
UTINYDB_API int udoc_set_object(UDoc *doc, const char *key, UDoc *owned);
UTINYDB_API int udoc_set_array(UDoc *doc, const char *key, UVec *owned);

/* Getters — return default if missing (NULL/0/0.0).
 * Conversion policy (documented):
 *   get_dbl(int)   -> (double)value           e.g. 25 -> 25.0
 *   get_int(double)-> truncates toward zero   e.g. 25.9 -> 25
 *   get_int(bool)  -> 0/1
 *   non-numeric -> 0 / 0.0 / NULL (missing and wrong type are both 0)
 * The returned const char* is owned by the doc and is invalidated by any
 * subsequent mutation of the document (set/remove/rename/free). */
UTINYDB_API const char *udoc_get_str(const UDoc *doc, const char *key);
UTINYDB_API long long   udoc_get_int(const UDoc *doc, const char *key);
UTINYDB_API double      udoc_get_dbl(const UDoc *doc, const char *key);
UTINYDB_API int         udoc_get_bool(const UDoc *doc, const char *key);
UTINYDB_API UValType    udoc_get_type(const UDoc *doc, const char *key);

/* Strict getters: 1 only if the field exists with EXACTLY that type. */
UTINYDB_API int udoc_try_get_str(const UDoc *doc, const char *key, const char **out);
UTINYDB_API int udoc_try_get_int(const UDoc *doc, const char *key, long long *out);
UTINYDB_API int udoc_try_get_dbl(const UDoc *doc, const char *key, double *out);
UTINYDB_API int udoc_try_get_bool(const UDoc *doc, const char *key, int *out);

/* Getters with explicit default: default when missing OR wrong type. */
UTINYDB_API const char *udoc_get_str_or(const UDoc *doc, const char *key, const char *def);
UTINYDB_API long long   udoc_get_int_or(const UDoc *doc, const char *key, long long def);
UTINYDB_API double      udoc_get_dbl_or(const UDoc *doc, const char *key, double def);
UTINYDB_API int         udoc_get_bool_or(const UDoc *doc, const char *key, int def);

/* String length of a string field, -1 if missing/not a string.
 * Note: embedded NULs are truncated by udoc_get_str (C strings). */
UTINYDB_API int udoc_get_str_len(const UDoc *doc, const char *key);

/* Utilities */
UTINYDB_API int         udoc_has(const UDoc *doc, const char *key);
UTINYDB_API int         udoc_contains_key(const UDoc *doc, const char *key); /* alias of udoc_has */
UTINYDB_API int         udoc_id(const UDoc *doc);            /* -1 if NULL */
UTINYDB_API size_t      udoc_field_count(const UDoc *doc);   /* 0 if NULL */
UTINYDB_API int         udoc_remove_field(UDoc *doc, const char *key); /* 1 removed, 0 absent */
UTINYDB_API int         udoc_rename_field(UDoc *doc, const char *old_key, const char *new_key);
UTINYDB_API void        udoc_clear(UDoc *doc);               /* drop fields, keep doc */
UTINYDB_API int         udoc_reserve(UDoc *doc, size_t n_fields); /* preallocate */

/* Field iteration (index-based; UField pointer invalidated by any mutation) */
UTINYDB_API const UField *udoc_field_at(const UDoc *doc, size_t index);

/* Deep document equality (order-insensitive, includes nested values).
 * Both NULL -> 1; one NULL -> 0. */
UTINYDB_API int udoc_equals(const UDoc *a, const UDoc *b);

/* Equality query match: every field of `query` must equal the same field
 * of `doc` (strict types). NULL or empty query matches everything.
 * This is the predicate behind ucol_find()/ucol_exists(). */
UTINYDB_API int udoc_matches(const UDoc *doc, const UDoc *query);

/* ============================================================
 * Query engine — comparison operators + DNF groups
 * ============================================================ */

typedef enum {
    UQ_EQ = 0,     /* strict equality (same type)        */
    UQ_NE,         /* not equal; missing field never matches */
    UQ_GT, UQ_GTE, UQ_LT, UQ_LTE,   /* numbers (int/double mix) or strings */
    UQ_CONTAINS,   /* string contains substring          */
    UQ_STARTS,     /* string starts with prefix          */
    UQ_ENDS,       /* string ends with suffix            */
    UQ_EXISTS      /* field present (any type)           */
} UQOp;

typedef struct UQuery UQuery;   /* opaque */

/* Options for ucol_query() — all fields optional; use uq_opts_default(). */
typedef struct {
    int         limit;          /* < 0 = unlimited */
    int         offset;         /* >= 0 rows to skip after matching */
    const char *sort_field;     /* NULL = keep insertion order */
    int         sort_desc;      /* 0 = ascending, 1 = descending */
    const char *const *proj;    /* fields to keep (plus _id); NULL = all */
    int         proj_count;     /* number of proj fields */
} UQOpts;

/* Result of ucol_query(): carries docs + ownership + error code. */
typedef struct UResult UResult; /* opaque */

/* Query builder. All conditions added since the last uq_group() are
 * AND-ed; groups are OR-ed (disjunctive normal form), so any boolean
 * combination can be expressed. uq_new() starts with one empty group
 * (matches everything). NULL query in find/count/delete matches all. */
UTINYDB_API UQuery *uq_new(void);
UTINYDB_API void    uq_free(UQuery *q);           /* NULL ok */
UTINYDB_API void    uq_clear(UQuery *q);          /* back to "match all" */
UTINYDB_API int     uq_group(UQuery *q);          /* start a new OR group */

UTINYDB_API int uq_add_int(UQuery *q, UQOp op, const char *field, long long v);
UTINYDB_API int uq_add_dbl(UQuery *q, UQOp op, const char *field, double v);
UTINYDB_API int uq_add_str(UQuery *q, UQOp op, const char *field, const char *v);
UTINYDB_API int uq_add_bool(UQuery *q, UQOp op, const char *field, int v);
UTINYDB_API int uq_add_null(UQuery *q, UQOp op, const char *field);

/* Does the query match this document? (NULL query -> 1) */
UTINYDB_API int uq_matches(const UQuery *q, const UDoc *doc);

/* Default options: unlimited, no sort, no projection. */
UTINYDB_API void uq_opts_default(UQOpts *opts);

/* ============================================================
 * UCollection — Named collection of documents
 * ============================================================ */

/* Access — utinydb_collection() CREATES the collection on first use.
 * Names: non-empty, <= 64 chars, [A-Za-z0-9_-], first char [A-Za-z_];
 * "_meta" is reserved (file-format section). Invalid name -> NULL +
 * UTINYDB_ERR_INVALID. utinydb_get_collection() never creates. */
UTINYDB_API UCollection *utinydb_collection(UTinyDB *db, const char *name);
UTINYDB_API UCollection *utinydb_get_collection(const UTinyDB *db, const char *name);
UTINYDB_API int          utinydb_has_collection(const UTinyDB *db, const char *name);
/* Fill `out` with up to `max` collection names (no allocation).
 * Returns the number of names written. */
UTINYDB_API int  utinydb_collection_names(const UTinyDB *db, const char **out, int max);
/* Drop: 1 = collection existed, 0 = it did not (not an error) */
UTINYDB_API int  utinydb_drop(UTinyDB *db, const char *name);
UTINYDB_API size_t utinydb_collection_count(const UTinyDB *db);

/* Collection info */
UTINYDB_API const char *ucol_name(const UCollection *col);
UTINYDB_API UTinyDB    *ucol_database(const UCollection *col); /* may be NULL */

/* Insert — the document is CLONED internally; the caller keeps ownership
 * of `doc` and must udoc_free() it. Returns the internal stored copy
 * (do NOT free; invalidated by delete/clear/reload/drop). A user-supplied
 * "_id" field is IGNORED: _id is always the auto-increment value. */
UTINYDB_API UDoc *ucol_insert(UCollection *col, const UDoc *doc);
/* Insert many: preallocates, skips NULL entries, saves ONCE (not per doc).
 * Returns the number of inserted docs. On mid-loop invalid entries the
 * behaviour is PARTIAL insert (already-inserted docs stay). */
UTINYDB_API int ucol_insert_many(UCollection *col, const UDoc **docs, size_t count);

/* Find — returned UDoc* are INTERNAL pointers: do not free them.
 * The UVec itself must be uvec_free()'d. Pointers are invalidated by
 * ucol_delete/ucol_clear/ucol_reload/utinydb_drop. */
UTINYDB_API UDoc *ucol_get(const UCollection *col, int id);
UTINYDB_API const UDoc *ucol_get_const(const UCollection *col, int id);
UTINYDB_API UDoc *ucol_find_one(const UCollection *col, const UDoc *query);
UTINYDB_API UVec *ucol_find(const UCollection *col, const UDoc *query);
UTINYDB_API UVec *ucol_find_all(const UCollection *col);
/* Same as ucol_find but the vector OWNS deep clones: uvec_free() is not
 * enough — pass the vector to uvec_free_clone() or free each doc. */
UTINYDB_API UVec *ucol_find_clone(const UCollection *col, const UDoc *query);
UTINYDB_API void  uvec_free_clone(UVec *docs);
UTINYDB_API size_t ucol_count(const UCollection *col);
UTINYDB_API int    ucol_is_empty(const UCollection *col);
UTINYDB_API int    ucol_exists(const UCollection *col, const UDoc *query);
UTINYDB_API int    ucol_exists_id(const UCollection *col, int id);
UTINYDB_API int    ucol_next_id(const UCollection *col);  /* inspection/debug */
UTINYDB_API UDoc  *ucol_first(const UCollection *col);
UTINYDB_API UDoc  *ucol_last(const UCollection *col);

/* Advanced queries (see UQuery above) */
UTINYDB_API UVec    *ucol_find_where(const UCollection *col, const UQuery *q);
UTINYDB_API UResult *ucol_query(const UCollection *col, const UQuery *q,
                                const UQOpts *opts);   /* opts may be NULL */
UTINYDB_API size_t   ucol_count_where(const UCollection *col, const UQuery *q);
/* Update/Delete with a UQuery; return the number of affected docs. */
UTINYDB_API int ucol_update_where(UCollection *col, const UQuery *q, const UDoc *data);
UTINYDB_API int ucol_delete_where(UCollection *col, const UQuery *q);

/* Update — merges data fields into matching docs. "_id" in `data` is
 * never applied (the id is immutable). Returns the number of updated
 * docs; 0 = no match or invalid args. NULL query matches everything. */
UTINYDB_API int ucol_update(UCollection *col, const UDoc *query, const UDoc *data);
/* 1 = updated, 0 = no such id, -1 = invalid args */
UTINYDB_API int ucol_update_by_id(UCollection *col, int id, const UDoc *data);

/* Delete — returns the number of deleted docs (0 = none/invalid args). */
UTINYDB_API int ucol_delete(UCollection *col, const UDoc *query);
/* 1 = deleted, 0 = no such id, -1 = invalid args */
UTINYDB_API int ucol_delete_by_id(UCollection *col, int id);
/* 1 = docs were removed, 0 = nothing to remove (or NULL col) */
UTINYDB_API int ucol_clear(UCollection *col);

/* ============================================================
 * UResult — result set with ownership + error code
 * ============================================================ */

UTINYDB_API void   uresult_free(UResult *r);      /* frees owned docs too; NULL ok */
UTINYDB_API size_t uresult_count(const UResult *r);
UTINYDB_API UDoc  *uresult_get(const UResult *r, size_t i);  /* NULL if OOB */
UTINYDB_API int    uresult_error(const UResult *r);          /* UTinyDBErr */
/* Escape hatch: the underlying vector. If uresult_owned()==1 the docs are
 * clones owned by the UResult — free the whole result, not the vector. */
UTINYDB_API UVec  *uresult_docs(UResult *r);
UTINYDB_API int    uresult_owned(const UResult *r);

/* Non-macro iteration helpers over a find() UVec */
UTINYDB_API size_t uvec_count(const UVec *results);
UTINYDB_API UDoc  *uvec_get_doc(const UVec *results, size_t i);

/* ============================================================
 * Aggregations
 * ============================================================
 *
 * Legacy convenience (return 0 when there is no data — ambiguous with a
 * real 0; prefer the _out variants which return 1/0 success):
 *   min/max/avg/sum over numeric fields; missing and non-numeric values
 *   are skipped; empty collection -> 0.
 */
UTINYDB_API long long ucol_min_int(const UCollection *col, const char *field);
UTINYDB_API long long ucol_max_int(const UCollection *col, const char *field);
UTINYDB_API double    ucol_avg(const UCollection *col, const char *field);
UTINYDB_API long long ucol_sum_int(const UCollection *col, const char *field);

/* Exact variants: return 1 if at least one numeric value contributed,
 * 0 otherwise (then *out is set to 0). NULL out -> 0. */
UTINYDB_API int ucol_min_int_out(const UCollection *col, const char *field, long long *out);
UTINYDB_API int ucol_max_int_out(const UCollection *col, const char *field, long long *out);
UTINYDB_API int ucol_avg_out(const UCollection *col, const char *field, double *out);
UTINYDB_API int ucol_sum_int_out(const UCollection *col, const char *field, long long *out);
/* Number of docs where the field is present (any type). */
UTINYDB_API size_t ucol_count_field(const UCollection *col, const char *field);

/* ============================================================
 * UTinyDB — Main database
 * ============================================================ */

/* Open options — pass NULL to utinydb_open_full() for defaults. */
typedef struct {
    int         pretty;           /* 1 = indented JSON (default)          */
    int         auto_save;        /* 1 = save after each mutation (default)*/
    int         backup_on_save;   /* 1 = keep path.bak of the previous file*/
    int         read_only;        /* 1 = never write to disk              */
    long long   max_file_bytes;   /* 0 = UTINYDB_DEFAULT_MAX_FILE_BYTES   */
} UTinyDBOptions;

UTINYDB_API void utinydb_options_default(UTinyDBOptions *opts);

/* Open/create. Missing file -> empty database. Existing but invalid file
 * (bad JSON, newer version, bad _id) -> NULL + last error reason via
 * utinydb_validate_file() on the path. path==NULL -> in-memory. */
UTINYDB_API UTinyDB *utinydb_open(const char *path);
UTINYDB_API UTinyDB *utinydb_open_opts(const char *path, int pretty, int auto_save);
UTINYDB_API UTinyDB *utinydb_open_full(const char *path, const UTinyDBOptions *opts);
UTINYDB_API UTinyDB *utinydb_memory(void);

/* Close: saves if dirty (unless read-only), frees everything.
 * Returns 1 = clean, 0 = save failed (the db is freed regardless —
 * this is the only way to learn about close-time save errors). */
UTINYDB_API int utinydb_close(UTinyDB *db);   /* NULL -> 1 (nothing to do) */

/* Atomic save (tmp + fsync + rename): 1 = success, 0 = error.
 * Only writes when dirty (unless forced... save() is always a write;
 * close() and end_batch() save only when dirty). */
UTINYDB_API int utinydb_save(UTinyDB *db);
/* Reload: 1 = success, 0 = error; on error the db is left empty. */
UTINYDB_API int utinydb_reload(UTinyDB *db);
/* Export to another path: atomic. Does NOT change utinydb_path().
 * 1 = success, 0 = error. */
UTINYDB_API int utinydb_export(UTinyDB *db, const char *path);
/* Save-as: atomic write to `path` AND switch the current path on success.
 * 1 = success, 0 = error (path unchanged on failure). */
UTINYDB_API int utinydb_save_as(UTinyDB *db, const char *path);

/* ============================================================
 * CSV — RFC 4180 import/export (utdb-csv spec v1)
 * ============================================================
 * Writing: UTF-8, CRLF record endings (final CRLF included), minimal
 * quoting (delimiter/quote/CR/LF only, internal quotes doubled),
 * optional header row, columns = union of fields with _id first.
 * Reading: CR/LF/CRLF accepted, BOM ignored, blank lines skipped, last
 * record may lack its terminator, quoted content preserved verbatim.
 * Type inference (infer_types): unquoted empty -> null, true/false ->
 * bool, integer without leading zeros -> int, number with fraction or
 * exponent -> float, else string. A QUOTED field is always a string
 * ("007", "" and "30" round-trip as strings).
 * escape_formulas prefixes a single quote on strings starting with
 * = + - @ TAB CR LF (OWASP ASVS V1.2.10; numbers untouched).
 * Import is atomic: the whole text/file is parsed first; any structural
 * error leaves the collection unchanged and returns -1.
 * _id column: valid unique ids in [1, INT_MAX] are preserved, anything
 * else (invalid, duplicate, colliding) gets the next auto id. */

typedef struct {
    const char *delimiter;     /* single byte; NULL/"" -> ',' (default)  */
    int  header;               /* 1 = write/require header row  (def 1)  */
    int  infer_types;          /* 1 = infer types on import     (def 1)  */
    int  escape_formulas;      /* 1 = prefix ' on =+-@...       (def 0)  */
    int  bom;                  /* 1 = write UTF-8 BOM (export)   (def 0)  */
} UtCsvOptions;

UTINYDB_API void utinydb_csv_options_default(UtCsvOptions *opts);

/* Render the collection as CSV text (caller frees; NULL on bad args). */
UTINYDB_API char *ucol_to_csv(const UCollection *col, const UtCsvOptions *opts);
/* Write CSV to a file. 1 = success, 0 = failure (bad args / I/O). */
UTINYDB_API int ucol_export_csv(const UCollection *col, const char *path,
                                const UtCsvOptions *opts);
/* Import CSV text. Returns rows imported (>= 0) or -1 on a structural
 * error (collection unchanged). */
UTINYDB_API int ucol_from_csv(UCollection *col, const char *text,
                              const UtCsvOptions *opts);
/* Import a CSV file. Same return as ucol_from_csv (-1 on I/O too). */
UTINYDB_API int ucol_import_csv(UCollection *col, const char *path,
                                const UtCsvOptions *opts);

/* Current path (NULL for in-memory databases). Owned by the db;
 * invalidated by save_as()/close(). */
UTINYDB_API const char *utinydb_path(const UTinyDB *db);
UTINYDB_API int utinydb_is_memory(const UTinyDB *db);
UTINYDB_API int utinydb_is_dirty(const UTinyDB *db);

/* Batch mode: suppress auto-save until the outermost end_batch(),
 * which saves once if dirty. Nesting is counted. */
UTINYDB_API void utinydb_begin_batch(UTinyDB *db);
UTINYDB_API int  utinydb_end_batch(UTinyDB *db);  /* 1 ok / 0 save error */

/* Last error of this instance (UTINYDB_OK when all is well).
 * NULL db -> UTINYDB_ERR_NULL. */
UTINYDB_API int  utinydb_last_error(const UTinyDB *db);
UTINYDB_API void utinydb_clear_error(UTinyDB *db);

/* Validate a file WITHOUT opening a database.
 * Returns UTINYDB_OK if the file is a valid UTinyDB file, else the
 * precise error code (use utinydb_strerror() on the result). */
UTINYDB_API UTinyDBErr utinydb_validate_file(const char *path);

/* Custom allocator (global, set once before first use; NULL slot ->
 * libc). Allocations made before the call keep their allocator. */
typedef void *(*UTinyDBAllocFn)(size_t size);
typedef void *(*UTinyDBReallocFn)(void *ptr, size_t size);
typedef void  (*UTinyDBFreeFn)(void *ptr);
UTINYDB_API void utinydb_set_allocator(UTinyDBAllocFn a, UTinyDBReallocFn r, UTinyDBFreeFn f);

/* ============================================================
 * Convenience macros
 * ============================================================ */

/* Quick document builder — requires a local UDoc* named _udoc_tmp */
#define UDOC_STR(k, v)  udoc_set_str(_udoc_tmp, (k), (v))
#define UDOC_INT(k, v)  udoc_set_int(_udoc_tmp, (k), (long long)(v))
#define UDOC_DBL(k, v)  udoc_set_dbl(_udoc_tmp, (k), (v))
#define UDOC_BOOL(k, v) udoc_set_bool(_udoc_tmp, (k), (v))

/* Iterate over find() results. Creates loop variables:
 *   _ucol_v  (UVec*), _ucol_i (int), `var` (UDoc*).
 * `results` is evaluated exactly once. The docs are INTERNAL — do not
 * free them; uvec_free(results) when done. */
#define ucol_foreach(results, var)                                         \
    for (UVec *_ucol_v = (results); _ucol_v != NULL; _ucol_v = NULL)       \
        for (int _ucol_i = 0; _ucol_i < uvec_size(_ucol_v); _ucol_i++)     \
            for (UDoc *var = *(UDoc **)uvec_get(_ucol_v, _ucol_i);         \
                 var != NULL; var = NULL)

/* Iterate over a document's fields. Creates:
 *   _udoc_i (size_t), `k` (const char*), `v` (const UVal*).
 * Both are read-only views invalidated by any mutation of `doc`. */
#define udoc_foreach(doc, k, v)                                            \
    for (size_t _udoc_i = 0; _udoc_i < udoc_field_count(doc); _udoc_i++)   \
        for (const UField *_udoc_f = udoc_field_at((doc), _udoc_i);        \
             _udoc_f != NULL; _udoc_f = NULL)                              \
            for (const char *k = _udoc_f->key; k != NULL; k = NULL)        \
                for (const UVal *v = &_udoc_f->value; v != NULL; v = NULL)

#endif /* UTINYDB_H */
