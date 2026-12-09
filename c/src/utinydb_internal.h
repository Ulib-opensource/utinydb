/*
 * utinydb_internal.h — internal structures & helpers.
 * NOT part of the public API. Included only by src/ .c files (and by the
 * white-box tests, which verify internal invariants).
 */

#ifndef UTINYDB_INTERNAL_H
#define UTINYDB_INTERNAL_H

#include "utinydb.h"

#ifdef UTINYDB_THREAD_SAFE
#include <pthread.h>
#endif

/* ============================================================
 * Structures (opaque in the public header)
 * ============================================================ */

struct UDoc {
    UField *fields;
    size_t  count;
    size_t  capacity;
    int     _id;
};

/* Hook list node (utinydb_hooks.c) */
typedef struct UtHookNode {
    int      event;      /* UtHookEvent */
    int      is_ops;     /* 0 = doc hook, 1 = ops hook            */
    union {
        UtDocHookFn  doc_fn;
        UtOpsHookFn  ops_fn;
    } fn;
    void    *user;
    struct UtHookNode *next;
} UtHookNode;

struct UCollection {
    char   *name;
    UDoc  **docs;
    size_t  count;
    size_t  capacity;
    int     next_id;
    UTinyDB *db;   /* back-pointer to owning database (may be NULL) */
    UtHookNode *hooks;  /* before/after middleware (may be NULL)   */
    void *schema;       /* UtSchema* (utinydb_schema.c, may be NULL) */
    void *indexes;      /* UtIndexList* (utinydb_index.c, may be NULL) */
};

struct UTinyDB {
    char         *path;            /* NULL = in-memory */
    UCollection **collections;
    size_t        col_count;
    size_t        col_capacity;
    int           auto_save;
    int           pretty;
    int           backup_on_save;  /* keep path.bak on each save */
    int           read_only;       /* refuse writes to disk */
    void         *meta_indexes;    /* load-time _meta.indexes array
                                    (UtMetaCol, utdb__meta_index_add) —
                                    consumed by restore, then freed; the
                                    save path regenerates from the live
                                    collections                        */
    size_t        meta_index_count;
    int           dirty;           /* unsaved mutations pending */
    int           batch_depth;     /* begin/end_batch nesting level */
    int           tx_depth;        /* 1 while an outermost transaction
                                    * is active (nested joins do not
                                    * increment — python _tx_depth) */
    int           version;         /* current file-format version of
                                    * this instance (bumped by
                                    * utinydb_migrate — python version) */
    int           lock_fd;         /* held <path>.lock handle (-1 = none;
                                    * python FileLock) */
    int           stamp_valid;     /* stamp_* hold the last known stat */
    long long     stamp_mtime_ns;  /* freshness stamp (mtime ns)  */
    long long     stamp_size;      /* freshness stamp (size)      */
    int           codec;           /* UTINYDB_CODEC_* (file content) */
    char         *passphrase;      /* owned copy of opts passphrase */
    const UTinyDBStorage *storage; /* custom backend (NULL = file) */
    void         *active_tx;       /* UTinyDBTx* of that transaction
                                    * (utinydb_tx.c) */
    long long     max_file_bytes;  /* load guard */
    int           last_error;      /* UTinyDBErr of last failing call */
    void         *query_cache;     /* UQueryCache* (utinydb_cache.c) */
#ifdef UTINYDB_THREAD_SAFE
    pthread_mutex_t mutex;         /* recursive: save may be re-entered */
#endif
};

/* Migrations (utinydb_migrate.c) */
int  utdb__auto_migrate(UTinyDB *db);      /* 1 = ok */
int  utdb__max_supported_version(void);    /* FORMAT or registry max */

/* Query cache (utinydb_cache.c) */
void utdb__cache_invalidate(UTinyDB *db, const char *collection);
void utdb__cache_free(UTinyDB *db);
/* Lookup/store for ucol_find (1 = hit, 0 = miss). */
int  utdb__cache_get(UTinyDB *db, const char *collection,
                     const UDoc *cond, UVec *out);
void utdb__cache_put(UTinyDB *db, const char *collection,
                     const UDoc *cond, UVec *refs);

/* Hooks (utinydb_hooks.c) */
void utdb__hooks_free(UCollection *col);
void utdb__schema_free(UCollection *col);
int  utdb__schema_validate(const UCollection *col, UDoc *doc,
                           int inserting);

/* Indexes (utinydb_index.c) */
void utdb__indexes_free(UCollection *col);
int  utdb__indexes_before_insert(UCollection *col, UDoc *doc);
void utdb__indexes_after_insert(UCollection *col, UDoc *doc);
void utdb__indexes_remove(UCollection *col, UDoc *doc);
void utdb__indexes_clear(UCollection *col);
int  utdb__indexes_rebuild(UCollection *col);
int  utdb__index_lookup(UCollection *col, const UDoc *cond,
                        UVec **out);
char *utdb__indexes_json(const UCollection *col, int pretty,
                         int indent);   /* malloc'd, utdb__free */
void utdb__indexes_restore(UTinyDB *db);
void utdb__meta_indexes_free(UTinyDB *db);
int  utdb__meta_index_add(UTinyDB *db, const char *collection,
                          char **fields, size_t n_fields, int unique);
int  utdb__has_hooks(const UCollection *col, int event);
/* BEFORE_* doc event: *doc may be replaced (ownership swap).
 * 0 = continue, non-zero = abort. */
int  utdb__run_before_doc(UCollection *col, int event, UDoc **doc);
/* AFTER_* / DELETE doc events (replacement ignored). */
int  utdb__run_after_doc(UCollection *col, int event, UDoc *doc);
/* BEFORE_UPDATE ops event (read-only view). */
int  utdb__run_ops_hook(UCollection *col, int event,
                        const UOp *ops, size_t count);

/* JSON parser/writer (implemented in utinydb_json.c) */
int   utinydb__json_parse(UTinyDB *db, const char *json);
char *utinydb__json_write(UTinyDB *db, int pretty);   /* caller frees */
/* Parse ONE JSON object (a JSONL line) into a new UDoc; NULL on error. */
UDoc *utinydb__json_parse_doc(const char *json);
/* Compact JSON rendering of one doc; caller frees with utdb__free. */
char *utinydb__json_write_doc(const UDoc *doc);

/* Shared helpers (utinydb.c) */
void  utdb__mark_dirty(UTinyDB *db);
void  utdb__auto_save(UTinyDB *db);                   /* honors batch/read-only */
void *utdb__malloc(size_t size);                      /* fatal on OOM */
void *utdb__realloc(void *ptr, size_t size);          /* fatal on OOM */
void *utdb__free(void *ptr);                          /* NULL ok */
char *utdb__strdup(const char *s);

/* Match predicate used by find/update/delete (NULL query -> 1) */
int udoc__matches(const UDoc *doc, const UDoc *query);

/* Query predicate (uq_matches implementation lives in uquery.c) */

/* Thread-safety shims (no-ops unless UTINYDB_THREAD_SAFE) */
void utdb__lock(UTinyDB *db);
void utdb__unlock(UTinyDB *db);

/* Collection-level lock via col->db (no-op if col->db == NULL) */
#define UCOL_LOCK(col)   do { if ((col) && (col)->db) utdb__lock((col)->db); } while (0)
#define UCOL_UNLOCK(col) do { if ((col) && (col)->db) utdb__unlock((col)->db); } while (0)

/* Content codecs (utinydb_codec.c): malloc'd result, NULL = failure;
 * encode() returns NULL for UTINYDB_CODEC_NONE (keep the raw text). */
char *utdb__codec_encode(const char *content, int codec,
                         const char *passphrase);
char *utdb__codec_decode(const char *content, int codec,
                         const char *passphrase);

#endif /* UTINYDB_INTERNAL_H */
