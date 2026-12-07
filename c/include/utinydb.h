/*
 * UTinyDB — Universal TinyDB (C)
 * Lightweight JSON document database
 *
 * Depends on: UList (ulist.h), UIO (uio.h), uprintf (uprintf.h)
 *
 * Usage:
 *   #include "utinydb.h"
 *
 *   UTinyDB *db = utinydb_open("data.json");
 *   UCollection *users = utinydb_collection(db, "users");
 *
 *   UDoc *doc = udoc_new();
 *   udoc_set_str(doc, "name", "Alice");
 *   udoc_set_int(doc, "age", 25);
 *   ucol_insert(users, doc);
 *   udoc_free(doc);
 *
 *   utinydb_close(db);
 */

#ifndef UTINYDB_H
#define UTINYDB_H

#include <stdlib.h>
#include <string.h>
#include <stdio.h>

/* Dependencies */
#include "ulist.h"
#include "uio.h"
#include "uprintf.h"

/* ============================================================
 * Value types
 * ============================================================ */

typedef enum {
    UTDB_NULL = 0,
    UTDB_BOOL,
    UTDB_INT,
    UTDB_DOUBLE,
    UTDB_STRING
} UValType;

typedef struct {
    UValType type;
    union {
        int       bool_val;
        long long int_val;
        double    dbl_val;
        char     *str_val;
    };
} UVal;

/* ============================================================
 * UDoc — Document (key-value pairs)
 * ============================================================ */

typedef struct {
    char *key;
    UVal  value;
} UField;

typedef struct {
    UField *fields;
    int     count;
    int     capacity;
    int     _id;
} UDoc;

/* Creation / Destruction */
UDoc       *udoc_new(void);
void        udoc_free(UDoc *doc);
UDoc       *udoc_clone(const UDoc *doc);

/* Setters */
void        udoc_set_str(UDoc *doc, const char *key, const char *val);
void        udoc_set_int(UDoc *doc, const char *key, long long val);
void        udoc_set_dbl(UDoc *doc, const char *key, double val);
void        udoc_set_bool(UDoc *doc, const char *key, int val);
void        udoc_set_null(UDoc *doc, const char *key);

/* Getters (return default if missing: NULL/0/0.0) */
const char *udoc_get_str(const UDoc *doc, const char *key);
long long   udoc_get_int(const UDoc *doc, const char *key);
double      udoc_get_dbl(const UDoc *doc, const char *key);
int         udoc_get_bool(const UDoc *doc, const char *key);
UValType    udoc_get_type(const UDoc *doc, const char *key);

/* Utilities */
int         udoc_has(const UDoc *doc, const char *key);
int         udoc_id(const UDoc *doc);
int         udoc_field_count(const UDoc *doc);
void        udoc_remove_field(UDoc *doc, const char *key);

/* ============================================================
 * UCollection — Named collection of documents
 * ============================================================ */

typedef struct {
    char   *name;
    UDoc  **docs;
    int     count;
    int     capacity;
    int     next_id;
    void   *db;  /* back-pointer to UTinyDB */
} UCollection;

/* ============================================================
 * UTinyDB — Main database
 * ============================================================ */

typedef struct {
    char         *path;
    UCollection **collections;
    int           col_count;
    int           col_capacity;
    int           auto_save;
    int           pretty;
} UTinyDB;

/* Database lifecycle */
UTinyDB    *utinydb_open(const char *path);
UTinyDB    *utinydb_open_opts(const char *path, int pretty, int auto_save);
UTinyDB    *utinydb_memory(void);
void        utinydb_close(UTinyDB *db);
void        utinydb_save(UTinyDB *db);
void        utinydb_reload(UTinyDB *db);
int         utinydb_export(UTinyDB *db, const char *path);

/* Collection access */
UCollection *utinydb_collection(UTinyDB *db, const char *name);
void         utinydb_drop(UTinyDB *db, const char *name);
int          utinydb_collection_count(UTinyDB *db);

/* ============================================================
 * CRUD operations
 * ============================================================ */

/* Insert — doc is cloned internally, caller keeps ownership */
UDoc       *ucol_insert(UCollection *col, const UDoc *doc);
int         ucol_insert_many(UCollection *col, const UDoc **docs, int count);

/* Find */
UDoc       *ucol_get(UCollection *col, int id);
UDoc       *ucol_find_one(UCollection *col, const UDoc *query);
UVec       *ucol_find(UCollection *col, const UDoc *query);
UVec       *ucol_find_all(UCollection *col);
int         ucol_count(UCollection *col);
int         ucol_exists(UCollection *col, const UDoc *query);

/* Update — merges data fields into matching docs */
int         ucol_update(UCollection *col, const UDoc *query, const UDoc *data);
int         ucol_update_by_id(UCollection *col, int id, const UDoc *data);

/* Delete */
int         ucol_delete(UCollection *col, const UDoc *query);
int         ucol_delete_by_id(UCollection *col, int id);
void        ucol_clear(UCollection *col);

/* ============================================================
 * Aggregations
 * ============================================================ */

long long   ucol_min_int(UCollection *col, const char *field);
long long   ucol_max_int(UCollection *col, const char *field);
double      ucol_avg(UCollection *col, const char *field);
long long   ucol_sum_int(UCollection *col, const char *field);

/* ============================================================
 * Convenience macros
 * ============================================================ */

/* Quick document builder */
#define UDOC_STR(k, v)  udoc_set_str(_udoc_tmp, (k), (v))
#define UDOC_INT(k, v)  udoc_set_int(_udoc_tmp, (k), (long long)(v))
#define UDOC_DBL(k, v)  udoc_set_dbl(_udoc_tmp, (k), (v))
#define UDOC_BOOL(k, v) udoc_set_bool(_udoc_tmp, (k), (v))

/* Iterate over find results (UVec of UDoc*) */
#define ucol_foreach(results, var)                                         \
    for (int _ucol_i = 0; _ucol_i < uvec_size(results); _ucol_i++)        \
        for (UDoc *var = *(UDoc **)uvec_get((results), _ucol_i); var; var = NULL)

/* ============================================================
 * Internal — JSON parser/writer (used by utinydb_save/load)
 * ============================================================ */

/* Parse JSON string into database collections */
int  utinydb__json_parse(UTinyDB *db, const char *json);

/* Write database to JSON string (caller must free) */
char *utinydb__json_write(UTinyDB *db, int pretty);

#endif /* UTINYDB_H */
