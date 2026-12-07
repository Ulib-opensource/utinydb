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

struct UCollection {
    char   *name;
    UDoc  **docs;
    size_t  count;
    size_t  capacity;
    int     next_id;
    UTinyDB *db;   /* back-pointer to owning database (may be NULL) */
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
    int           dirty;           /* unsaved mutations pending */
    int           batch_depth;     /* begin/end_batch nesting level */
    long long     max_file_bytes;  /* load guard */
    int           last_error;      /* UTinyDBErr of last failing call */
#ifdef UTINYDB_THREAD_SAFE
    pthread_mutex_t mutex;         /* recursive: save may be re-entered */
#endif
};

/* JSON parser/writer (implemented in utinydb_json.c) */
int   utinydb__json_parse(UTinyDB *db, const char *json);
char *utinydb__json_write(UTinyDB *db, int pretty);   /* caller frees */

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

#endif /* UTINYDB_INTERNAL_H */
