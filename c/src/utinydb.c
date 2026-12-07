/*
 * utinydb.c — Core implementation: UDoc, UCollection, UTinyDB
 */

#include "utinydb.h"

/* ============================================================
 * Internal helpers
 * ============================================================ */

static void *utdb__malloc(size_t size)
{
    void *p = malloc(size);
    if (!p) {
        ufprintf(stderr, "utinydb: out of memory (%zu bytes)\n", size);
        exit(1);
    }
    return p;
}

static void *utdb__realloc(void *ptr, size_t size)
{
    void *p = realloc(ptr, size);
    if (!p && size > 0) {
        ufprintf(stderr, "utinydb: out of memory (realloc %zu bytes)\n", size);
        exit(1);
    }
    return p;
}

static char *utdb__strdup(const char *s)
{
    if (!s) return NULL;
    size_t len = strlen(s);
    char *dup = (char *)utdb__malloc(len + 1);
    memcpy(dup, s, len + 1);
    return dup;
}

static void utdb__auto_save(UTinyDB *db)
{
    if (db && db->auto_save) {
        utinydb_save(db);
    }
}

/* ============================================================
 * UVal helpers
 * ============================================================ */

static void uval_free(UVal *v)
{
    if (v->type == UTDB_STRING) {
        free(v->str_val);
        v->str_val = NULL;
    }
    v->type = UTDB_NULL;
}

static int uval_eq(const UVal *a, const UVal *b)
{
    if (a->type != b->type) return 0;
    switch (a->type) {
        case UTDB_NULL:   return 1;
        case UTDB_BOOL:   return a->bool_val == b->bool_val;
        case UTDB_INT:    return a->int_val == b->int_val;
        case UTDB_DOUBLE: return a->dbl_val == b->dbl_val;
        case UTDB_STRING:
            if (!a->str_val && !b->str_val) return 1;
            if (!a->str_val || !b->str_val) return 0;
            return strcmp(a->str_val, b->str_val) == 0;
    }
    return 0;
}

/* ============================================================
 * UDoc — Document
 * ============================================================ */

#define UDOC_INIT_CAP 8

UDoc *udoc_new(void)
{
    UDoc *doc = (UDoc *)utdb__malloc(sizeof(UDoc));
    doc->fields = (UField *)utdb__malloc(sizeof(UField) * UDOC_INIT_CAP);
    doc->count = 0;
    doc->capacity = UDOC_INIT_CAP;
    doc->_id = -1;
    return doc;
}

void udoc_free(UDoc *doc)
{
    if (!doc) return;
    for (int i = 0; i < doc->count; i++) {
        free(doc->fields[i].key);
        uval_free(&doc->fields[i].value);
    }
    free(doc->fields);
    free(doc);
}

UDoc *udoc_clone(const UDoc *doc)
{
    if (!doc) return NULL;
    UDoc *out = udoc_new();
    out->_id = doc->_id;
    for (int i = 0; i < doc->count; i++) {
        UField *f = &doc->fields[i];
        switch (f->value.type) {
            case UTDB_NULL:   udoc_set_null(out, f->key); break;
            case UTDB_BOOL:   udoc_set_bool(out, f->key, f->value.bool_val); break;
            case UTDB_INT:    udoc_set_int(out, f->key, f->value.int_val); break;
            case UTDB_DOUBLE: udoc_set_dbl(out, f->key, f->value.dbl_val); break;
            case UTDB_STRING: udoc_set_str(out, f->key, f->value.str_val); break;
        }
    }
    return out;
}

static UField *udoc__find_field(const UDoc *doc, const char *key)
{
    if (!doc || !key) return NULL;
    for (int i = 0; i < doc->count; i++) {
        if (strcmp(doc->fields[i].key, key) == 0)
            return &doc->fields[i];
    }
    return NULL;
}

static UField *udoc__ensure_field(UDoc *doc, const char *key)
{
    UField *f = udoc__find_field(doc, key);
    if (f) {
        uval_free(&f->value);
        return f;
    }
    /* Add new field */
    if (doc->count >= doc->capacity) {
        doc->capacity *= 2;
        doc->fields = (UField *)utdb__realloc(doc->fields,
                                               sizeof(UField) * (size_t)doc->capacity);
    }
    f = &doc->fields[doc->count++];
    f->key = utdb__strdup(key);
    f->value.type = UTDB_NULL;
    return f;
}

/* Setters */

void udoc_set_str(UDoc *doc, const char *key, const char *val)
{
    if (!doc || !key) return;
    UField *f = udoc__ensure_field(doc, key);
    f->value.type = UTDB_STRING;
    f->value.str_val = utdb__strdup(val);
}

void udoc_set_int(UDoc *doc, const char *key, long long val)
{
    if (!doc || !key) return;
    UField *f = udoc__ensure_field(doc, key);
    f->value.type = UTDB_INT;
    f->value.int_val = val;
}

void udoc_set_dbl(UDoc *doc, const char *key, double val)
{
    if (!doc || !key) return;
    UField *f = udoc__ensure_field(doc, key);
    f->value.type = UTDB_DOUBLE;
    f->value.dbl_val = val;
}

void udoc_set_bool(UDoc *doc, const char *key, int val)
{
    if (!doc || !key) return;
    UField *f = udoc__ensure_field(doc, key);
    f->value.type = UTDB_BOOL;
    f->value.bool_val = val ? 1 : 0;
}

void udoc_set_null(UDoc *doc, const char *key)
{
    if (!doc || !key) return;
    UField *f = udoc__ensure_field(doc, key);
    f->value.type = UTDB_NULL;
}

/* Getters */

const char *udoc_get_str(const UDoc *doc, const char *key)
{
    UField *f = udoc__find_field(doc, key);
    if (f && f->value.type == UTDB_STRING) return f->value.str_val;
    return NULL;
}

long long udoc_get_int(const UDoc *doc, const char *key)
{
    UField *f = udoc__find_field(doc, key);
    if (!f) return 0;
    if (f->value.type == UTDB_INT) return f->value.int_val;
    if (f->value.type == UTDB_DOUBLE) return (long long)f->value.dbl_val;
    if (f->value.type == UTDB_BOOL) return f->value.bool_val;
    return 0;
}

double udoc_get_dbl(const UDoc *doc, const char *key)
{
    UField *f = udoc__find_field(doc, key);
    if (!f) return 0.0;
    if (f->value.type == UTDB_DOUBLE) return f->value.dbl_val;
    if (f->value.type == UTDB_INT) return (double)f->value.int_val;
    return 0.0;
}

int udoc_get_bool(const UDoc *doc, const char *key)
{
    UField *f = udoc__find_field(doc, key);
    if (f && f->value.type == UTDB_BOOL) return f->value.bool_val;
    return 0;
}

UValType udoc_get_type(const UDoc *doc, const char *key)
{
    UField *f = udoc__find_field(doc, key);
    if (f) return f->value.type;
    return UTDB_NULL;
}

int udoc_has(const UDoc *doc, const char *key)
{
    return udoc__find_field(doc, key) != NULL;
}

int udoc_id(const UDoc *doc)
{
    return doc ? doc->_id : -1;
}

int udoc_field_count(const UDoc *doc)
{
    return doc ? doc->count : 0;
}

void udoc_remove_field(UDoc *doc, const char *key)
{
    if (!doc || !key) return;
    for (int i = 0; i < doc->count; i++) {
        if (strcmp(doc->fields[i].key, key) == 0) {
            free(doc->fields[i].key);
            uval_free(&doc->fields[i].value);
            /* Shift remaining */
            for (int j = i; j < doc->count - 1; j++)
                doc->fields[j] = doc->fields[j + 1];
            doc->count--;
            return;
        }
    }
}

/* ============================================================
 * UCollection
 * ============================================================ */

#define UCOL_INIT_CAP 16

static UCollection *ucol__new(const char *name, UTinyDB *db)
{
    UCollection *col = (UCollection *)utdb__malloc(sizeof(UCollection));
    col->name = utdb__strdup(name);
    col->docs = (UDoc **)utdb__malloc(sizeof(UDoc *) * UCOL_INIT_CAP);
    col->count = 0;
    col->capacity = UCOL_INIT_CAP;
    col->next_id = 1;
    col->db = db;
    return col;
}

static void ucol__free(UCollection *col)
{
    if (!col) return;
    for (int i = 0; i < col->count; i++)
        udoc_free(col->docs[i]);
    free(col->docs);
    free(col->name);
    free(col);
}

static int udoc__matches(const UDoc *doc, const UDoc *query)
{
    if (!query || query->count == 0) return 1;
    for (int i = 0; i < query->count; i++) {
        UField *qf = &query->fields[i];
        UField *df = udoc__find_field(doc, qf->key);
        if (!df) return 0;
        if (!uval_eq(&df->value, &qf->value)) return 0;
    }
    return 1;
}

static void ucol__grow(UCollection *col)
{
    if (col->count >= col->capacity) {
        col->capacity *= 2;
        col->docs = (UDoc **)utdb__realloc(col->docs,
                                            sizeof(UDoc *) * (size_t)col->capacity);
    }
}

/* Insert */

UDoc *ucol_insert(UCollection *col, const UDoc *doc)
{
    if (!col || !doc) return NULL;
    UDoc *clone = udoc_clone(doc);
    clone->_id = col->next_id++;
    /* Set _id field in the document */
    udoc_set_int(clone, "_id", clone->_id);

    ucol__grow(col);
    col->docs[col->count++] = clone;

    utdb__auto_save((UTinyDB *)col->db);
    return clone;
}

int ucol_insert_many(UCollection *col, const UDoc **docs, int count)
{
    if (!col || !docs) return 0;
    int inserted = 0;
    for (int i = 0; i < count; i++) {
        if (ucol_insert(col, docs[i]))
            inserted++;
    }
    return inserted;
}

/* Find */

UDoc *ucol_get(UCollection *col, int id)
{
    if (!col) return NULL;
    for (int i = 0; i < col->count; i++) {
        if (col->docs[i]->_id == id)
            return col->docs[i];
    }
    return NULL;
}

UDoc *ucol_find_one(UCollection *col, const UDoc *query)
{
    if (!col) return NULL;
    for (int i = 0; i < col->count; i++) {
        if (udoc__matches(col->docs[i], query))
            return col->docs[i];
    }
    return NULL;
}

UVec *ucol_find(UCollection *col, const UDoc *query)
{
    UVec *results = uvec_new(sizeof(UDoc *));
    if (!col) return results;
    for (int i = 0; i < col->count; i++) {
        if (udoc__matches(col->docs[i], query))
            uvec_add(results, &col->docs[i]);
    }
    return results;
}

UVec *ucol_find_all(UCollection *col)
{
    return ucol_find(col, NULL);
}

int ucol_count(UCollection *col)
{
    return col ? col->count : 0;
}

int ucol_exists(UCollection *col, const UDoc *query)
{
    return ucol_find_one(col, query) != NULL;
}

/* Update */

static void udoc__merge(UDoc *target, const UDoc *data)
{
    for (int i = 0; i < data->count; i++) {
        UField *f = &data->fields[i];
        /* Skip _id — don't overwrite */
        if (strcmp(f->key, "_id") == 0) continue;
        switch (f->value.type) {
            case UTDB_NULL:   udoc_set_null(target, f->key); break;
            case UTDB_BOOL:   udoc_set_bool(target, f->key, f->value.bool_val); break;
            case UTDB_INT:    udoc_set_int(target, f->key, f->value.int_val); break;
            case UTDB_DOUBLE: udoc_set_dbl(target, f->key, f->value.dbl_val); break;
            case UTDB_STRING: udoc_set_str(target, f->key, f->value.str_val); break;
        }
    }
}

int ucol_update(UCollection *col, const UDoc *query, const UDoc *data)
{
    if (!col || !data) return 0;
    int updated = 0;
    for (int i = 0; i < col->count; i++) {
        if (udoc__matches(col->docs[i], query)) {
            udoc__merge(col->docs[i], data);
            updated++;
        }
    }
    if (updated > 0) utdb__auto_save((UTinyDB *)col->db);
    return updated;
}

int ucol_update_by_id(UCollection *col, int id, const UDoc *data)
{
    if (!col || !data) return 0;
    UDoc *doc = ucol_get(col, id);
    if (!doc) return 0;
    udoc__merge(doc, data);
    utdb__auto_save((UTinyDB *)col->db);
    return 1;
}

/* Delete */

int ucol_delete(UCollection *col, const UDoc *query)
{
    if (!col) return 0;
    int deleted = 0;
    int i = 0;
    while (i < col->count) {
        if (udoc__matches(col->docs[i], query)) {
            udoc_free(col->docs[i]);
            for (int j = i; j < col->count - 1; j++)
                col->docs[j] = col->docs[j + 1];
            col->count--;
            deleted++;
        } else {
            i++;
        }
    }
    if (deleted > 0) utdb__auto_save((UTinyDB *)col->db);
    return deleted;
}

int ucol_delete_by_id(UCollection *col, int id)
{
    if (!col) return 0;
    for (int i = 0; i < col->count; i++) {
        if (col->docs[i]->_id == id) {
            udoc_free(col->docs[i]);
            for (int j = i; j < col->count - 1; j++)
                col->docs[j] = col->docs[j + 1];
            col->count--;
            utdb__auto_save((UTinyDB *)col->db);
            return 1;
        }
    }
    return 0;
}

void ucol_clear(UCollection *col)
{
    if (!col) return;
    for (int i = 0; i < col->count; i++)
        udoc_free(col->docs[i]);
    col->count = 0;
    utdb__auto_save((UTinyDB *)col->db);
}

/* Aggregations */

long long ucol_min_int(UCollection *col, const char *field)
{
    if (!col || col->count == 0) return 0;
    long long min_val = 0;
    int found = 0;
    for (int i = 0; i < col->count; i++) {
        if (udoc_has(col->docs[i], field)) {
            long long v = udoc_get_int(col->docs[i], field);
            if (!found || v < min_val) { min_val = v; found = 1; }
        }
    }
    return min_val;
}

long long ucol_max_int(UCollection *col, const char *field)
{
    if (!col || col->count == 0) return 0;
    long long max_val = 0;
    int found = 0;
    for (int i = 0; i < col->count; i++) {
        if (udoc_has(col->docs[i], field)) {
            long long v = udoc_get_int(col->docs[i], field);
            if (!found || v > max_val) { max_val = v; found = 1; }
        }
    }
    return max_val;
}

double ucol_avg(UCollection *col, const char *field)
{
    if (!col || col->count == 0) return 0.0;
    double sum = 0.0;
    int n = 0;
    for (int i = 0; i < col->count; i++) {
        if (udoc_has(col->docs[i], field)) {
            UValType t = udoc_get_type(col->docs[i], field);
            if (t == UTDB_INT || t == UTDB_DOUBLE) {
                sum += udoc_get_dbl(col->docs[i], field);
                n++;
            }
        }
    }
    return n > 0 ? sum / n : 0.0;
}

long long ucol_sum_int(UCollection *col, const char *field)
{
    if (!col) return 0;
    long long sum = 0;
    for (int i = 0; i < col->count; i++) {
        if (udoc_has(col->docs[i], field))
            sum += udoc_get_int(col->docs[i], field);
    }
    return sum;
}

/* ============================================================
 * UTinyDB — Database
 * ============================================================ */

#define UDB_INIT_CAP 4

UTinyDB *utinydb_open_opts(const char *path, int pretty, int auto_save)
{
    UTinyDB *db = (UTinyDB *)utdb__malloc(sizeof(UTinyDB));
    db->path = path ? utdb__strdup(path) : NULL;
    db->collections = (UCollection **)utdb__malloc(sizeof(UCollection *) * UDB_INIT_CAP);
    db->col_count = 0;
    db->col_capacity = UDB_INIT_CAP;
    db->auto_save = auto_save;
    db->pretty = pretty;

    /* Load from file if exists */
    if (path && uio_exists(path) && uio_is_file(path)) {
        char *json = uio_read(path);
        if (json) {
            utinydb__json_parse(db, json);
            free(json);
        }
    }
    return db;
}

UTinyDB *utinydb_open(const char *path)
{
    return utinydb_open_opts(path, 1, 1);
}

UTinyDB *utinydb_memory(void)
{
    return utinydb_open_opts(NULL, 1, 0);
}

void utinydb_close(UTinyDB *db)
{
    if (!db) return;
    if (db->path)
        utinydb_save(db);
    for (int i = 0; i < db->col_count; i++)
        ucol__free(db->collections[i]);
    free(db->collections);
    free(db->path);
    free(db);
}

void utinydb_save(UTinyDB *db)
{
    if (!db || !db->path) return;
    char *json = utinydb__json_write(db, db->pretty);
    if (json) {
        uio_write(db->path, json);
        free(json);
    }
}

void utinydb_reload(UTinyDB *db)
{
    if (!db || !db->path) return;
    /* Free existing collections */
    for (int i = 0; i < db->col_count; i++)
        ucol__free(db->collections[i]);
    db->col_count = 0;

    char *json = uio_read(db->path);
    if (json) {
        utinydb__json_parse(db, json);
        free(json);
    }
}

int utinydb_export(UTinyDB *db, const char *path)
{
    if (!db || !path) return 0;
    char *json = utinydb__json_write(db, db->pretty);
    if (!json) return 0;
    int ok = uio_write(path, json);
    free(json);
    return ok;
}

UCollection *utinydb_collection(UTinyDB *db, const char *name)
{
    if (!db || !name) return NULL;
    /* Search existing */
    for (int i = 0; i < db->col_count; i++) {
        if (strcmp(db->collections[i]->name, name) == 0)
            return db->collections[i];
    }
    /* Create new */
    if (db->col_count >= db->col_capacity) {
        db->col_capacity *= 2;
        db->collections = (UCollection **)utdb__realloc(
            db->collections, sizeof(UCollection *) * (size_t)db->col_capacity);
    }
    UCollection *col = ucol__new(name, db);
    db->collections[db->col_count++] = col;
    return col;
}

void utinydb_drop(UTinyDB *db, const char *name)
{
    if (!db || !name) return;
    for (int i = 0; i < db->col_count; i++) {
        if (strcmp(db->collections[i]->name, name) == 0) {
            ucol__free(db->collections[i]);
            for (int j = i; j < db->col_count - 1; j++)
                db->collections[j] = db->collections[j + 1];
            db->col_count--;
            utdb__auto_save(db);
            return;
        }
    }
}

int utinydb_collection_count(UTinyDB *db)
{
    return db ? db->col_count : 0;
}
