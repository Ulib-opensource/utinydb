/*
 * utinydb.c — Core implementation: UVal, UDoc, UCollection, UTinyDB
 */

#include "utinydb_internal.h"

#include <sys/stat.h>
#include <sys/types.h>
#ifndef _WIN32
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

#include <errno.h>
#include <limits.h>
#include <stdint.h>

#ifdef UTINYDB_THREAD_SAFE
#include <pthread.h>
#endif

/* ============================================================
 * Allocator (custom hooks, libc by default)
 * ============================================================ */

static UTinyDBAllocFn   utdb_alloc_fn   = NULL;
static UTinyDBReallocFn utdb_realloc_fn = NULL;
static UTinyDBFreeFn    utdb_free_fn    = NULL;

void utinydb_set_allocator(UTinyDBAllocFn a, UTinyDBReallocFn r, UTinyDBFreeFn f)
{
    utdb_alloc_fn   = a;
    utdb_realloc_fn = r;
    utdb_free_fn    = f;
}

void *utdb__malloc(size_t size)
{
    void *p = utdb_alloc_fn ? utdb_alloc_fn(size) : malloc(size);
    if (!p) {
        ufprintf(stderr, "utinydb: out of memory (%zu bytes)\n", size);
        exit(1);
    }
    return p;
}

void *utdb__realloc(void *ptr, size_t size)
{
    void *p = utdb_realloc_fn ? utdb_realloc_fn(ptr, size) : realloc(ptr, size);
    if (!p && size > 0) {
        ufprintf(stderr, "utinydb: out of memory (realloc %zu bytes)\n", size);
        exit(1);
    }
    return p;
}

void *utdb__free(void *ptr)
{
    if (!ptr) return NULL;
    if (utdb_free_fn) utdb_free_fn(ptr);
    else free(ptr);
    return NULL;
}

char *utdb__strdup(const char *s)
{
    if (!s) return NULL;
    size_t len = strlen(s);
    char *dup = (char *)utdb__malloc(len + 1);
    memcpy(dup, s, len + 1);
    return dup;
}

/* ============================================================
 * Thread-safety shims (no-ops without UTINYDB_THREAD_SAFE)
 * ============================================================ */

void utdb__lock(UTinyDB *db)
{
#ifdef UTINYDB_THREAD_SAFE
    if (db) pthread_mutex_lock(&db->mutex);
#else
    (void)db;
#endif
}

void utdb__unlock(UTinyDB *db)
{
#ifdef UTINYDB_THREAD_SAFE
    if (db) pthread_mutex_unlock(&db->mutex);
#else
    (void)db;
#endif
}

/* ============================================================
 * UVal — constructors / deep free / clone / equality
 * ============================================================ */

UVal uval_null(void)
{
    UVal v;
    v.type = UTDB_NULL;
    v.int_val = 0;
    return v;
}

UVal uval_bool(int b)
{
    UVal v;
    v.type = UTDB_BOOL;
    v.bool_val = b ? 1 : 0;
    return v;
}

UVal uval_int(long long i)
{
    UVal v;
    v.type = UTDB_INT;
    v.int_val = i;
    return v;
}

UVal uval_dbl(double d)
{
    UVal v;
    v.type = UTDB_DOUBLE;
    v.dbl_val = d;
    return v;
}

UVal uval_str(const char *s)
{
    UVal v;
    v.type = UTDB_STRING;
    v.str_val = s ? utdb__strdup(s) : NULL;
    return v;
}

UVal uval_object(UDoc *owned)
{
    UVal v;
    v.type = UTDB_OBJECT;
    v.obj_val = owned;
    return v;
}

UVal uval_array(UVec *owned)
{
    UVal v;
    v.type = UTDB_ARRAY;
    v.arr_val = owned;
    return v;
}

void uval_free(UVal *v)
{
    if (!v) return;
    switch (v->type) {
        case UTDB_STRING:
            utdb__free(v->str_val);
            v->str_val = NULL;
            break;
        case UTDB_OBJECT:
            udoc_free(v->obj_val);
            v->obj_val = NULL;
            break;
        case UTDB_ARRAY:
            if (v->arr_val) {
                for (int i = 0; i < uvec_size(v->arr_val); i++)
                    uval_free((UVal *)uvec_get(v->arr_val, i));
                uvec_free(v->arr_val);
                v->arr_val = NULL;
            }
            break;
        default:
            break;
    }
    v->type = UTDB_NULL;
}

UVal uval_clone(const UVal *v)
{
    if (!v) return uval_null();
    switch (v->type) {
        case UTDB_BOOL:   return uval_bool(v->bool_val);
        case UTDB_INT:    return uval_int(v->int_val);
        case UTDB_DOUBLE: return uval_dbl(v->dbl_val);
        case UTDB_STRING: return uval_str(v->str_val);
        case UTDB_OBJECT:
            return uval_object(v->obj_val ? udoc_clone(v->obj_val) : NULL);
        case UTDB_ARRAY: {
            UVal out = uval_null();
            out.type = UTDB_ARRAY;
            out.arr_val = v->arr_val ? uvec_new(sizeof(UVal)) : NULL;
            if (out.arr_val) {
                for (int i = 0; i < uvec_size(v->arr_val); i++) {
                    UVal e = uval_clone((const UVal *)uvec_get(v->arr_val, i));
                    uvec_add(out.arr_val, &e);
                }
            }
            return out;
        }
        case UTDB_NULL:
        default:
            return uval_null();
    }
}

int uval_eq(const UVal *a, const UVal *b)
{
    if (!a || !b) return a == b;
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
        case UTDB_OBJECT:
            return udoc_equals(a->obj_val, b->obj_val);
        case UTDB_ARRAY: {
            if (!a->arr_val || !b->arr_val) return a->arr_val == b->arr_val;
            if (uvec_size(a->arr_val) != uvec_size(b->arr_val)) return 0;
            for (int i = 0; i < uvec_size(a->arr_val); i++) {
                if (!uval_eq((const UVal *)uvec_get(a->arr_val, i),
                             (const UVal *)uvec_get(b->arr_val, i)))
                    return 0;
            }
            return 1;
        }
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
    for (size_t i = 0; i < doc->count; i++) {
        utdb__free(doc->fields[i].key);
        uval_free(&doc->fields[i].value);
    }
    utdb__free(doc->fields);
    utdb__free(doc);
}

UDoc *udoc_clone(const UDoc *doc)
{
    if (!doc) return NULL;
    UDoc *out = udoc_new();
    out->_id = doc->_id;
    for (size_t i = 0; i < doc->count; i++) {
        const UField *f = &doc->fields[i];
        switch (f->value.type) {
            case UTDB_NULL:   udoc_set_null(out, f->key); break;
            case UTDB_BOOL:   udoc_set_bool(out, f->key, f->value.bool_val); break;
            case UTDB_INT:    udoc_set_int(out, f->key, f->value.int_val); break;
            case UTDB_DOUBLE: udoc_set_dbl(out, f->key, f->value.dbl_val); break;
            case UTDB_STRING: udoc_set_str(out, f->key, f->value.str_val); break;
            case UTDB_OBJECT: {
                UDoc *child = f->value.obj_val ? udoc_clone(f->value.obj_val) : NULL;
                udoc_set_object(out, f->key, child);
                break;
            }
            case UTDB_ARRAY: {
                UVal tmp = uval_clone(&f->value);
                udoc_set_array(out, f->key, tmp.arr_val);
                break;
            }
        }
    }
    return out;
}

static UField *udoc__find_field(const UDoc *doc, const char *key)
{
    if (!doc || !key) return NULL;
    for (size_t i = 0; i < doc->count; i++) {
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
    if (doc->count >= doc->capacity) {
        doc->capacity *= 2;
        doc->fields = (UField *)utdb__realloc(doc->fields,
                                               sizeof(UField) * doc->capacity);
    }
    f = &doc->fields[doc->count++];
    f->key = utdb__strdup(key);
    f->value.type = UTDB_NULL;
    return f;
}

/* Setters */

int udoc_set_str(UDoc *doc, const char *key, const char *val)
{
    if (!doc || !key) return 0;
    if (!val) return udoc_set_null(doc, key);
    UField *f = udoc__ensure_field(doc, key);
    f->value.type = UTDB_STRING;
    f->value.str_val = utdb__strdup(val);
    return 1;
}

int udoc_set_strn(UDoc *doc, const char *key, const char *val, size_t len)
{
    if (!doc || !key) return 0;
    if (!val) return udoc_set_null(doc, key);
    UField *f = udoc__ensure_field(doc, key);
    char *buf = (char *)utdb__malloc(len + 1);
    memcpy(buf, val, len);
    buf[len] = '\0';
    f->value.type = UTDB_STRING;
    f->value.str_val = buf;
    return 1;
}

int udoc_set_int(UDoc *doc, const char *key, long long val)
{
    if (!doc || !key) return 0;
    UField *f = udoc__ensure_field(doc, key);
    f->value.type = UTDB_INT;
    f->value.int_val = val;
    return 1;
}

int udoc_set_dbl(UDoc *doc, const char *key, double val)
{
    if (!doc || !key) return 0;
    UField *f = udoc__ensure_field(doc, key);
    f->value.type = UTDB_DOUBLE;
    f->value.dbl_val = val;
    return 1;
}

int udoc_set_bool(UDoc *doc, const char *key, int val)
{
    if (!doc || !key) return 0;
    UField *f = udoc__ensure_field(doc, key);
    f->value.type = UTDB_BOOL;
    f->value.bool_val = val ? 1 : 0;
    return 1;
}

int udoc_set_null(UDoc *doc, const char *key)
{
    if (!doc || !key) return 0;
    UField *f = udoc__ensure_field(doc, key);
    f->value.type = UTDB_NULL;
    return 1;
}

int udoc_set_object(UDoc *doc, const char *key, UDoc *owned)
{
    if (!doc || !key) return 0;   /* ownership stays with the caller */
    if (!owned) return udoc_set_null(doc, key);
    UField *f = udoc__ensure_field(doc, key);
    f->value.type = UTDB_OBJECT;
    f->value.obj_val = owned;
    return 1;
}

int udoc_set_array(UDoc *doc, const char *key, UVec *owned)
{
    if (!doc || !key) return 0;
    if (!owned) return udoc_set_null(doc, key);
    UField *f = udoc__ensure_field(doc, key);
    f->value.type = UTDB_ARRAY;
    f->value.arr_val = owned;
    return 1;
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

int udoc_try_get_str(const UDoc *doc, const char *key, const char **out)
{
    UField *f = udoc__find_field(doc, key);
    if (!f || f->value.type != UTDB_STRING || !out) return 0;
    *out = f->value.str_val;
    return 1;
}

int udoc_try_get_int(const UDoc *doc, const char *key, long long *out)
{
    UField *f = udoc__find_field(doc, key);
    if (!f || f->value.type != UTDB_INT || !out) return 0;
    *out = f->value.int_val;
    return 1;
}

int udoc_try_get_dbl(const UDoc *doc, const char *key, double *out)
{
    UField *f = udoc__find_field(doc, key);
    if (!f || f->value.type != UTDB_DOUBLE || !out) return 0;
    *out = f->value.dbl_val;
    return 1;
}

int udoc_try_get_bool(const UDoc *doc, const char *key, int *out)
{
    UField *f = udoc__find_field(doc, key);
    if (!f || f->value.type != UTDB_BOOL || !out) return 0;
    *out = f->value.bool_val;
    return 1;
}

const char *udoc_get_str_or(const UDoc *doc, const char *key, const char *def)
{
    const char *s = udoc_get_str(doc, key);
    return s ? s : def;
}

long long udoc_get_int_or(const UDoc *doc, const char *key, long long def)
{
    UField *f = udoc__find_field(doc, key);
    if (!f) return def;
    if (f->value.type == UTDB_INT) return f->value.int_val;
    if (f->value.type == UTDB_DOUBLE) return (long long)f->value.dbl_val;
    if (f->value.type == UTDB_BOOL) return f->value.bool_val;
    return def;
}

double udoc_get_dbl_or(const UDoc *doc, const char *key, double def)
{
    UField *f = udoc__find_field(doc, key);
    if (!f) return def;
    if (f->value.type == UTDB_DOUBLE) return f->value.dbl_val;
    if (f->value.type == UTDB_INT) return (double)f->value.int_val;
    return def;
}

int udoc_get_bool_or(const UDoc *doc, const char *key, int def)
{
    UField *f = udoc__find_field(doc, key);
    if (f && f->value.type == UTDB_BOOL) return f->value.bool_val;
    return def;
}

int udoc_get_str_len(const UDoc *doc, const char *key)
{
    const char *s = udoc_get_str(doc, key);
    return s ? (int)strlen(s) : -1;
}

int udoc_has(const UDoc *doc, const char *key)
{
    return udoc__find_field(doc, key) != NULL;
}

int udoc_contains_key(const UDoc *doc, const char *key)
{
    return udoc__find_field(doc, key) != NULL;
}

int udoc_id(const UDoc *doc)
{
    return doc ? doc->_id : -1;
}

size_t udoc_field_count(const UDoc *doc)
{
    return doc ? doc->count : 0;
}

int udoc_remove_field(UDoc *doc, const char *key)
{
    if (!doc || !key) return 0;
    for (size_t i = 0; i < doc->count; i++) {
        if (strcmp(doc->fields[i].key, key) == 0) {
            utdb__free(doc->fields[i].key);
            uval_free(&doc->fields[i].value);
            for (size_t j = i; j + 1 < doc->count; j++)
                doc->fields[j] = doc->fields[j + 1];
            doc->count--;
            return 1;
        }
    }
    return 0;
}

int udoc_rename_field(UDoc *doc, const char *old_key, const char *new_key)
{
    if (!doc || !old_key || !new_key) return 0;
    if (strcmp(old_key, new_key) == 0) return udoc_has(doc, old_key);
    if (udoc_has(doc, new_key)) return 0;          /* refuse overwrite */
    UField *f = udoc__find_field(doc, old_key);
    if (!f) return 0;
    utdb__free(f->key);
    f->key = utdb__strdup(new_key);
    return 1;
}

void udoc_clear(UDoc *doc)
{
    if (!doc) return;
    for (size_t i = 0; i < doc->count; i++) {
        utdb__free(doc->fields[i].key);
        uval_free(&doc->fields[i].value);
    }
    doc->count = 0;
}

int udoc_reserve(UDoc *doc, size_t n_fields)
{
    if (!doc) return 0;
    if (n_fields <= doc->capacity) return 1;
    doc->capacity = n_fields;
    doc->fields = (UField *)utdb__realloc(doc->fields,
                                          sizeof(UField) * doc->capacity);
    return 1;
}

const UField *udoc_field_at(const UDoc *doc, size_t index)
{
    if (!doc || index >= doc->count) return NULL;
    return &doc->fields[index];
}

int udoc_equals(const UDoc *a, const UDoc *b)
{
    if (a == b) return 1;
    if (!a || !b) return 0;
    if (a->count != b->count) return 0;
    for (size_t i = 0; i < a->count; i++) {
        const UField *fa = &a->fields[i];
        const UField *fb = udoc__find_field(b, fa->key);
        if (!fb) return 0;
        if (!uval_eq(&fa->value, &fb->value)) return 0;
    }
    return 1;
}

/* Resolve a query key on a document: dot paths walk into nested
 * OBJECTS only (python _resolve semantics — list indices are not
 * reachable from a query). Returns NULL when missing. */
static const UVal *udoc__resolve(const UDoc *doc, const char *key)
{
    const char *seg = key;
    const UDoc *cur_doc = doc;
    const UVal *cur_val = NULL;
    for (;;) {
        const char *dot = strchr(seg, '.');
        size_t len = dot ? (size_t)(dot - seg) : strlen(seg);
        const UField *f = NULL;
        for (size_t i = 0; i < cur_doc->count; i++) {
            if (strlen(cur_doc->fields[i].key) == len &&
                strncmp(cur_doc->fields[i].key, seg, len) == 0) {
                f = &cur_doc->fields[i];
                break;
            }
        }
        if (!f) return NULL;
        cur_val = &f->value;
        if (!dot) return cur_val;
        if (cur_val->type != UTDB_OBJECT || !cur_val->obj_val)
            return NULL;            /* python: dict walk only */
        cur_doc = cur_val->obj_val;
        seg = dot + 1;
    }
}

int udoc__matches(const UDoc *doc, const UDoc *query)
{
    if (!query || query->count == 0) return 1;
    if (!doc) return 0;
    for (size_t i = 0; i < query->count; i++) {
        const UField *qf = &query->fields[i];
        const UVal *dv = udoc__resolve(doc, qf->key);
        if (!dv) return 0;
        if (!uval_eq(dv, &qf->value)) return 0;
    }
    return 1;
}

int udoc_matches(const UDoc *doc, const UDoc *query)
{
    return udoc__matches(doc, query);
}

/* ============================================================
 * Collection name validation
 * ============================================================ */

#define UCOL_NAME_MAX 64

static int ucol__valid_name(const char *name)
{
    if (!name || name[0] == '\0') return 0;
    if (strcmp(name, "_meta") == 0) return 0;
    size_t n = strlen(name);
    if (n > UCOL_NAME_MAX) return 0;
    char c0 = name[0];
    if (!((c0 >= 'A' && c0 <= 'Z') || (c0 >= 'a' && c0 <= 'z') || c0 == '_'))
        return 0;
    for (size_t i = 1; i < n; i++) {
        char c = name[i];
        int ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                 (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok) return 0;
    }
    return 1;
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
    col->hooks = NULL;
    col->schema = NULL;
    col->indexes = NULL;
    return col;
}

static void ucol__free(UCollection *col)
{
    if (!col) return;
    utdb__hooks_free(col);
    utdb__schema_free(col);
    utdb__indexes_free(col);
    for (size_t i = 0; i < col->count; i++)
        udoc_free(col->docs[i]);
    utdb__free(col->docs);
    utdb__free(col->name);
    utdb__free(col);
}

static void ucol__grow(UCollection *col, size_t need)
{
    if (need <= col->capacity) return;
    size_t cap = col->capacity ? col->capacity : UCOL_INIT_CAP;
    while (cap < need) cap *= 2;
    col->capacity = cap;
    col->docs = (UDoc **)utdb__realloc(col->docs,
                                       sizeof(UDoc *) * col->capacity);
}

/* Dirty / auto-save plumbing */

void utdb__mark_dirty(UTinyDB *db)
{
    if (db) db->dirty = 1;
}

void utdb__auto_save(UTinyDB *db)
{
    if (!db) return;
    db->dirty = 1;
    if (db->auto_save && db->batch_depth == 0 && !db->read_only && db->path)
        utinydb_save(db);
}

const char *ucol_name(const UCollection *col)
{
    return col ? col->name : NULL;
}

UTinyDB *ucol_database(const UCollection *col)
{
    return col ? (UTinyDB *)col->db : NULL;
}

/* Insert */

UDoc *ucol_insert(UCollection *col, const UDoc *doc)
{
    if (!col || !doc) return NULL;
    UCOL_LOCK(col);
    UDoc *clone = udoc_clone(doc);
    if (utdb__has_hooks(col, UTINYDB_HOOK_BEFORE_INSERT)) {
        if (utdb__run_before_doc(col, UTINYDB_HOOK_BEFORE_INSERT,
                                 &clone) != 0) {
            udoc_free(clone);
            ((UTinyDB *)col->db)->last_error = UTINYDB_ERR_HOOK;
            UCOL_UNLOCK(col);
            return NULL;
        }
    }
    clone->_id = col->next_id++;
    udoc_set_int(clone, "_id", (long long)clone->_id);

    /* python: hooks -> id -> schema validate -> store. A rejected
     * insert frees the clone and reports ConstraintError. */
    if (col->schema &&
        utdb__schema_validate(col, clone, 1) != 0) {
        udoc_free(clone);
        UCOL_UNLOCK(col);
        return NULL;
    }
    /* unique indexes first — python raises BEFORE storing the doc */
    if (utdb__indexes_before_insert(col, clone) != 0) {
        udoc_free(clone);
        UCOL_UNLOCK(col);
        return NULL;
    }

    ucol__grow(col, col->count + 1);
    col->docs[col->count++] = clone;
    utdb__indexes_after_insert(col, clone);
    utdb__cache_invalidate((UTinyDB *)col->db, col->name);

    utdb__auto_save((UTinyDB *)col->db);
    if (utdb__run_after_doc(col, UTINYDB_HOOK_AFTER_INSERT,
                            clone) != 0) {
        /* python: after_insert exceptions propagate AFTER the doc
         * was stored — same here: stored + NULL + ERR_HOOK */
        ((UTinyDB *)col->db)->last_error = UTINYDB_ERR_HOOK;
        UCOL_UNLOCK(col);
        return NULL;
    }
    UCOL_UNLOCK(col);
    return clone;
}

int ucol_insert_many(UCollection *col, const UDoc **docs, size_t count)
{
    if (!col || !docs) return 0;
    UCOL_LOCK(col);
    /* Preallocate for the whole batch (item: préallouer dans insert_many) */
    ucol__grow(col, col->count + count);
    /* Suppress per-doc auto-save: one save at the end (item: ne pas sauver
     * après chaque insert dans insert_many). */
    UTinyDB *db = (UTinyDB *)col->db;
    int saved_auto = 0;
    if (db && db->auto_save && db->batch_depth == 0 && !db->read_only) {
        db->batch_depth++;
        saved_auto = 1;
    }
    size_t inserted = 0;
    for (size_t i = 0; i < count; i++) {
        if (!docs[i]) continue;   /* partial insert: skip invalid entries */
        UDoc *clone = udoc_clone(docs[i]);
        if (utdb__has_hooks(col, UTINYDB_HOOK_BEFORE_INSERT) &&
            utdb__run_before_doc(col, UTINYDB_HOOK_BEFORE_INSERT,
                                 &clone) != 0) {
            udoc_free(clone);
            ((UTinyDB *)col->db)->last_error = UTINYDB_ERR_HOOK;
            if (saved_auto) {
                db->batch_depth--;
                if (db->dirty && !db->read_only && db->path)
                    utinydb_save(db);
            } else {
                utdb__auto_save(db);
            }
            UCOL_UNLOCK(col);
            return -1;   /* earlier inserts stay (python exception) */
        }
        clone->_id = col->next_id++;
        udoc_set_int(clone, "_id", (long long)clone->_id);
        ucol__grow(col, col->count + 1);
        col->docs[col->count++] = clone;
        utdb__cache_invalidate((UTinyDB *)col->db, col->name);
        inserted++;
        if (utdb__run_after_doc(col, UTINYDB_HOOK_AFTER_INSERT,
                                clone) != 0) {
            ((UTinyDB *)col->db)->last_error = UTINYDB_ERR_HOOK;
            if (saved_auto) {
                db->batch_depth--;
                if (db->dirty && !db->read_only && db->path)
                    utinydb_save(db);
            } else {
                utdb__auto_save(db);
            }
            UCOL_UNLOCK(col);
            return -1;
        }
    }
    if (saved_auto) {
        db->batch_depth--;
        if (db->dirty && !db->read_only && db->path)
            utinydb_save(db);
    } else {
        utdb__auto_save(db);
    }
    UCOL_UNLOCK(col);
    return (int)inserted;
}

/* Find */

UDoc *ucol_get(const UCollection *col, int id)
{
    if (!col) return NULL;
    UCOL_LOCK(col);
    UDoc *found = NULL;
    for (size_t i = 0; i < col->count; i++) {
        if (col->docs[i]->_id == id) {
            found = col->docs[i];
            break;
        }
    }
    UCOL_UNLOCK(col);
    return found;
}

const UDoc *ucol_get_const(const UCollection *col, int id)
{
    return ucol_get(col, id);
}

int ucol_exists_id(const UCollection *col, int id)
{
    return ucol_get(col, id) != NULL;   /* ucol_get locks */
}

int ucol_next_id(const UCollection *col)
{
    if (!col) return 0;
    UCOL_LOCK(col);
    int n = col->next_id;
    UCOL_UNLOCK(col);
    return n;
}

UDoc *ucol_first(const UCollection *col)
{
    if (!col) return NULL;
    UCOL_LOCK(col);
    UDoc *d = col->count > 0 ? col->docs[0] : NULL;
    UCOL_UNLOCK(col);
    return d;
}

UDoc *ucol_last(const UCollection *col)
{
    if (!col) return NULL;
    UCOL_LOCK(col);
    UDoc *d = col->count > 0 ? col->docs[col->count - 1] : NULL;
    UCOL_UNLOCK(col);
    return d;
}

UDoc *ucol_find_one(const UCollection *col, const UDoc *query)
{
    if (!col) return NULL;
    UCOL_LOCK(col);
    UDoc *found = NULL;
    UVec *cand = NULL;
    if (query && utdb__index_lookup((UCollection *)col, query, &cand)) {
        /* index answered — python _find_raw (re-filter: matches() */
        for (int k = 0; k < uvec_size(cand); k++) {
            UDoc *d = *(UDoc **)uvec_get(cand, k);
            if (udoc__matches(d, query)) { found = d; break; }
        }
    } else {
        for (size_t i = 0; i < col->count; i++) {
            if (udoc__matches(col->docs[i], query)) {
                found = col->docs[i];
                break;
            }
        }
    }
    UCOL_UNLOCK(col);
    return found;
}

UVec *ucol_find(const UCollection *col, const UDoc *query)
{
    UVec *results = uvec_new(sizeof(UDoc *));
    if (!col) return results;
    UCOL_LOCK(col);
    UTinyDB *db = (UTinyDB *)col->db;
    /* Query cache (python find() parity): only document conditions
     * are cached — NULL = find_all mirrors python's non-dict
     * condition (never cached). */
    if (query && db && utdb__cache_get(db, col->name, query, results)) {
        UCOL_UNLOCK(col);
        return results;
    }
    UVec *cand = NULL;
    if (query && utdb__index_lookup((UCollection *)col, query, &cand)) {
        /* index answered — python _find_raw (re-filter: matches()) */
        for (int k = 0; k < uvec_size(cand); k++) {
            UDoc *d = *(UDoc **)uvec_get(cand, k);
            if (udoc__matches(d, query)) uvec_add(results, &d);
        }
    } else {
        for (size_t i = 0; i < col->count; i++) {
            if (udoc__matches(col->docs[i], query))
                uvec_add(results, &col->docs[i]);
        }
    }
    if (query)
        utdb__cache_put(db, col->name, query, results);
    UCOL_UNLOCK(col);
    return results;
}

UVec *ucol_find_all(const UCollection *col)
{
    return ucol_find(col, NULL);
}

UVec *ucol_find_clone(const UCollection *col, const UDoc *query)
{
    UVec *results = uvec_new(sizeof(UDoc *));
    if (!col) return results;
    UCOL_LOCK(col);
    for (size_t i = 0; i < col->count; i++) {
        if (udoc__matches(col->docs[i], query)) {
            UDoc *c = udoc_clone(col->docs[i]);
            uvec_add(results, &c);
        }
    }
    UCOL_UNLOCK(col);
    return results;
}

void uvec_free_clone(UVec *docs)
{
    if (!docs) return;
    for (int i = 0; i < uvec_size(docs); i++)
        udoc_free(*(UDoc **)uvec_get(docs, i));
    uvec_free(docs);
}

size_t ucol_count(const UCollection *col)
{
    if (!col) return 0;
    UCOL_LOCK(col);
    size_t n = col->count;
    UCOL_UNLOCK(col);
    return n;
}

int ucol_is_empty(const UCollection *col)
{
    return ucol_count(col) == 0;
}

int ucol_exists(const UCollection *col, const UDoc *query)
{
    return ucol_find_one(col, query) != NULL;
}

/* Update */

static void udoc__merge(UDoc *target, const UDoc *data)
{
    for (size_t i = 0; i < data->count; i++) {
        const UField *f = &data->fields[i];
        if (strcmp(f->key, "_id") == 0) continue;   /* _id is immutable */
        UField *tf = udoc__ensure_field(target, f->key);
        tf->value = uval_clone(&f->value);
    }
}

/* Per-document update with hooks (python _apply_update):
 * before_update may transform the payload, after_update observes the
 * committed doc. Returns 0 = ok, non-zero = abort (ERR_HOOK set). */
static int ucol__apply_update(UCollection *col, UDoc *doc,
                              const UDoc *data)
{
    UDoc *payload = (UDoc *)data;
    int owned = 0;
    if (utdb__has_hooks(col, UTINYDB_HOOK_BEFORE_UPDATE)) {
        payload = udoc_clone(data);
        owned = 1;
        if (utdb__run_before_doc(col, UTINYDB_HOOK_BEFORE_UPDATE,
                                 &payload) != 0) {
            udoc_free(payload);
            if (col->db) col->db->last_error = UTINYDB_ERR_HOOK;
            return -1;
        }
    }
    /* schema: python validates the candidate — no half-applied
     * update. Validate a prospective copy, then commit. */
    if (col->schema) {
        UDoc *cand = udoc_clone(doc);
        udoc__merge(cand, payload);
        int rc = utdb__schema_validate(col, cand, 0);
        udoc_free(cand);
        if (rc != 0) {
            if (owned) udoc_free(payload);
            UCOL_UNLOCK(col);
            return -1;
        }
    }
    udoc__merge(doc, payload);
    if (owned) udoc_free(payload);
    utdb__cache_invalidate((UTinyDB *)col->db, col->name);
    if (utdb__run_after_doc(col, UTINYDB_HOOK_AFTER_UPDATE, doc) != 0) {
        if (col->db) col->db->last_error = UTINYDB_ERR_HOOK;
        return -1;
    }
    return 0;
}

int ucol_update(UCollection *col, const UDoc *query, const UDoc *data)
{
    if (!col || !data) {
        if (col && col->db) ((UTinyDB *)col->db)->last_error = UTINYDB_ERR_NULL;
        return 0;
    }
    UCOL_LOCK(col);
    int updated = 0;
    for (size_t i = 0; i < col->count; i++) {
        if (udoc__matches(col->docs[i], query)) {
            if (ucol__apply_update(col, col->docs[i], data) != 0) {
                if (updated > 0) utdb__auto_save((UTinyDB *)col->db);
                UCOL_UNLOCK(col);
                return -1;   /* earlier docs stay committed */
            }
            updated++;
        }
    }
    if (updated > 0) {
        if (utdb__indexes_rebuild(col) != 0) {
            UCOL_UNLOCK(col);
            return -1;   /* docs stay committed (python) */
        }
        utdb__auto_save((UTinyDB *)col->db);
    }
    UCOL_UNLOCK(col);
    return updated;
}

int ucol_update_by_id(UCollection *col, int id, const UDoc *data)
{
    if (!col || !data) {
        if (col && col->db) ((UTinyDB *)col->db)->last_error = UTINYDB_ERR_NULL;
        return -1;
    }
    UCOL_LOCK(col);
    UDoc *doc = ucol_get(col, id);
    if (!doc) {
        UCOL_UNLOCK(col);
        return 0;
    }
    if (ucol__apply_update(col, doc, data) != 0) {
        UCOL_UNLOCK(col);
        return -1;
    }
    if (utdb__indexes_rebuild(col) != 0) {
        UCOL_UNLOCK(col);
        return -1;
    }
    utdb__auto_save((UTinyDB *)col->db);
    UCOL_UNLOCK(col);
    return 1;
}

int ucol_update_where(UCollection *col, const UQuery *q, const UDoc *data)
{
    if (!col || !data) return 0;
    UCOL_LOCK(col);
    int updated = 0;
    for (size_t i = 0; i < col->count; i++) {
        if (uq_matches(q, col->docs[i])) {
            if (ucol__apply_update(col, col->docs[i], data) != 0) {
                if (updated > 0) utdb__auto_save((UTinyDB *)col->db);
                UCOL_UNLOCK(col);
                return -1;
            }
            updated++;
        }
    }
    if (updated > 0) {
        if (utdb__indexes_rebuild(col) != 0) {
            UCOL_UNLOCK(col);
            return -1;
        }
        utdb__auto_save((UTinyDB *)col->db);
    }
    UCOL_UNLOCK(col);
    return updated;
}

/* Delete */

int ucol_delete(UCollection *col, const UDoc *query)
{
    if (!col) return 0;
    UCOL_LOCK(col);
    int deleted = 0;
    size_t i = 0;
    while (i < col->count) {
        if (udoc__matches(col->docs[i], query)) {
            if (utdb__run_after_doc(col, UTINYDB_HOOK_BEFORE_DELETE,
                                    col->docs[i]) != 0) {
                if (deleted > 0) utdb__auto_save((UTinyDB *)col->db);
                ((UTinyDB *)col->db)->last_error = UTINYDB_ERR_HOOK;
                UCOL_UNLOCK(col);
                return -1;   /* earlier deletions stay (python) */
            }
            UDoc *victim = col->docs[i];
            for (size_t j = i; j + 1 < col->count; j++)
                col->docs[j] = col->docs[j + 1];
            col->count--;
            utdb__indexes_remove(col, victim);
            deleted++;
            utdb__cache_invalidate((UTinyDB *)col->db, col->name);
            /* python: after_delete receives the removed-but-alive
             * dict — run it on the victim, then free */
            int hook_rc = utdb__run_after_doc(
                col, UTINYDB_HOOK_AFTER_DELETE, victim);
            udoc_free(victim);
            if (hook_rc != 0) {
                if (deleted > 0) utdb__auto_save((UTinyDB *)col->db);
                ((UTinyDB *)col->db)->last_error = UTINYDB_ERR_HOOK;
                UCOL_UNLOCK(col);
                return -1;
            }
        } else {
            i++;
        }
    }
    if (deleted > 0) utdb__auto_save((UTinyDB *)col->db);
    UCOL_UNLOCK(col);
    return deleted;
}

int ucol_delete_where(UCollection *col, const UQuery *q)
{
    if (!col) return 0;
    UCOL_LOCK(col);
    int deleted = 0;
    size_t i = 0;
    while (i < col->count) {
        if (uq_matches(q, col->docs[i])) {
            if (utdb__run_after_doc(col, UTINYDB_HOOK_BEFORE_DELETE,
                                    col->docs[i]) != 0) {
                if (deleted > 0) utdb__auto_save((UTinyDB *)col->db);
                ((UTinyDB *)col->db)->last_error = UTINYDB_ERR_HOOK;
                UCOL_UNLOCK(col);
                return -1;
            }
            UDoc *victim = col->docs[i];
            for (size_t j = i; j + 1 < col->count; j++)
                col->docs[j] = col->docs[j + 1];
            col->count--;
            utdb__indexes_remove(col, victim);
            deleted++;
            utdb__cache_invalidate((UTinyDB *)col->db, col->name);
            int hook_rc = utdb__run_after_doc(
                col, UTINYDB_HOOK_AFTER_DELETE, victim);
            udoc_free(victim);
            if (hook_rc != 0) {
                if (deleted > 0) utdb__auto_save((UTinyDB *)col->db);
                ((UTinyDB *)col->db)->last_error = UTINYDB_ERR_HOOK;
                UCOL_UNLOCK(col);
                return -1;
            }
        } else {
            i++;
        }
    }
    if (deleted > 0) utdb__auto_save((UTinyDB *)col->db);
    UCOL_UNLOCK(col);
    return deleted;
}

int ucol_delete_by_id(UCollection *col, int id)
{
    if (!col) return -1;
    UCOL_LOCK(col);
    for (size_t i = 0; i < col->count; i++) {
        if (col->docs[i]->_id == id) {
            if (utdb__run_after_doc(col, UTINYDB_HOOK_BEFORE_DELETE,
                                    col->docs[i]) != 0) {
                ((UTinyDB *)col->db)->last_error = UTINYDB_ERR_HOOK;
                UCOL_UNLOCK(col);
                return -1;
            }
            UDoc *victim = col->docs[i];
            for (size_t j = i; j + 1 < col->count; j++)
                col->docs[j] = col->docs[j + 1];
            col->count--;
            utdb__indexes_remove(col, victim);
            utdb__cache_invalidate((UTinyDB *)col->db, col->name);
            int hook_rc = utdb__run_after_doc(
                col, UTINYDB_HOOK_AFTER_DELETE, victim);
            udoc_free(victim);
            utdb__auto_save((UTinyDB *)col->db);
            UCOL_UNLOCK(col);
            if (hook_rc != 0) {
                ((UTinyDB *)col->db)->last_error = UTINYDB_ERR_HOOK;
                return -1;
            }
            return 1;
        }
    }
    UCOL_UNLOCK(col);
    return 0;
}

int ucol_clear(UCollection *col)
{
    if (!col) return 0;
    UCOL_LOCK(col);
    if (col->count == 0) {
        UCOL_UNLOCK(col);
        return 0;
    }
    for (size_t i = 0; i < col->count; i++)
        udoc_free(col->docs[i]);
    col->count = 0;
    utdb__indexes_clear(col);
    utdb__cache_invalidate((UTinyDB *)col->db, col->name);
    utdb__auto_save((UTinyDB *)col->db);
    UCOL_UNLOCK(col);
    return 1;
}

/* ============================================================
 * Aggregations
 * ============================================================ */

static int ucol__numeric_at(const UCollection *col, size_t i, const char *field,
                            double *out)
{
    UField *f = udoc__find_field(col->docs[i], field);
    if (!f) return 0;
    if (f->value.type == UTDB_INT) { *out = (double)f->value.int_val; return 1; }
    if (f->value.type == UTDB_DOUBLE) { *out = f->value.dbl_val; return 1; }
    return 0;   /* missing or non-numeric: skipped */
}

int ucol_min_int_out(const UCollection *col, const char *field, long long *out)
{
    if (!col || !field || !out) return 0;
    UCOL_LOCK(col);
    *out = 0;
    int found = 0;
    long long best = 0;
    for (size_t i = 0; i < col->count; i++) {
        double d;
        if (!ucol__numeric_at(col, i, field, &d)) continue;
        long long v = (long long)d;
        if (!found || v < best) { best = v; found = 1; }
    }
    *out = best;
    UCOL_UNLOCK(col);
    return found;
}

int ucol_max_int_out(const UCollection *col, const char *field, long long *out)
{
    if (!col || !field || !out) return 0;
    UCOL_LOCK(col);
    *out = 0;
    int found = 0;
    long long best = 0;
    for (size_t i = 0; i < col->count; i++) {
        double d;
        if (!ucol__numeric_at(col, i, field, &d)) continue;
        long long v = (long long)d;
        if (!found || v > best) { best = v; found = 1; }
    }
    *out = best;
    UCOL_UNLOCK(col);
    return found;
}

int ucol_sum_int_out(const UCollection *col, const char *field, long long *out)
{
    if (!col || !field || !out) return 0;
    UCOL_LOCK(col);
    *out = 0;
    int found = 0;
    long long sum = 0;
    for (size_t i = 0; i < col->count; i++) {
        double d;
        if (!ucol__numeric_at(col, i, field, &d)) continue;
        sum += (long long)d;
        found = 1;
    }
    *out = sum;
    UCOL_UNLOCK(col);
    return found;
}

int ucol_avg_out(const UCollection *col, const char *field, double *out)
{
    if (!col || !field || !out) return 0;
    UCOL_LOCK(col);
    *out = 0.0;
    double sum = 0.0;
    int n = 0;
    for (size_t i = 0; i < col->count; i++) {
        double d;
        if (!ucol__numeric_at(col, i, field, &d)) continue;
        sum += d;
        n++;
    }
    *out = n > 0 ? sum / n : 0.0;
    UCOL_UNLOCK(col);
    return n > 0;
}

long long ucol_min_int(const UCollection *col, const char *field)
{
    long long v = 0;
    ucol_min_int_out(col, field, &v);
    return v;
}

long long ucol_max_int(const UCollection *col, const char *field)
{
    long long v = 0;
    ucol_max_int_out(col, field, &v);
    return v;
}

double ucol_avg(const UCollection *col, const char *field)
{
    double v = 0.0;
    ucol_avg_out(col, field, &v);
    return v;
}

long long ucol_sum_int(const UCollection *col, const char *field)
{
    long long v = 0;
    ucol_sum_int_out(col, field, &v);
    return v;
}

size_t ucol_count_field(const UCollection *col, const char *field)
{
    if (!col || !field) return 0;
    UCOL_LOCK(col);
    size_t n = 0;
    for (size_t i = 0; i < col->count; i++) {
        if (udoc_has(col->docs[i], field)) n++;
    }
    UCOL_UNLOCK(col);
    return n;
}

/* ============================================================
 * UVec helpers (non-macro iteration)
 * ============================================================ */

size_t uvec_count(const UVec *results)
{
    return results ? (size_t)uvec_size(results) : 0;
}

UDoc *uvec_get_doc(const UVec *results, size_t i)
{
    if (!results || (int)i >= uvec_size(results)) return NULL;
    return *(UDoc **)uvec_get(results, (int)i);
}

/* ============================================================
 * Errors / version
 * ============================================================ */

const char *utinydb_strerror(int code)
{
    switch (code) {
        case UTINYDB_OK:           return "success";
        case UTINYDB_ERR_NULL:     return "NULL argument";
        case UTINYDB_ERR_IO:       return "I/O error (permission denied, disk full, or cannot create file)";
        case UTINYDB_ERR_JSON:     return "malformed JSON";
        case UTINYDB_ERR_INVALID:  return "invalid data (bad _id, wrong type, or reserved name)";
        case UTINYDB_ERR_VERSION:  return "file format version not supported by this build";
        case UTINYDB_ERR_MEMORY:   return "out of memory";
        case UTINYDB_ERR_READONLY: return "database opened read-only";
        case UTINYDB_ERR_CONSTRAINT: return "constraint violated (immutable field)";
        case UTINYDB_ERR_HOOK:      return "a hook aborted the operation";
        case UTINYDB_ERR_TRANSACTION: return "transaction already finished or commit failed";
        case UTINYDB_ERR_STORAGE:     return "storage failure (file lock held or backing store)";
        default:                   return "unknown error";
    }
}

const char *utinydb_version(void)
{
    return UTINYDB_VERSION_STRING;
}

int utinydb_last_error(const UTinyDB *db)
{
    return db ? db->last_error : UTINYDB_ERR_NULL;
}

void utinydb_clear_error(UTinyDB *db)
{
    if (db) db->last_error = UTINYDB_OK;
}

/* ============================================================
 * Atomic file write — tmp file + flush/fsync + rename.
 * A crash during save can never leave a truncated JSON file.
 * ============================================================
 */

static int utdb__write_atomic(const char *path, const char *content,
                              int backup)
{
    if (!path || !content) return 0;

    /* Optional backup of the previous file (path.bak) */
    if (backup && uio_exists(path)) {
        char *bak = (char *)malloc(strlen(path) + 5);
        if (bak) {
            memcpy(bak, path, strlen(path));
            memcpy(bak + strlen(path), ".bak", 5);
            uio_copy(path, bak);   /* best effort — failure is not fatal */
            free(bak);
        }
    }

    size_t plen = strlen(path);
    char *tmp = (char *)malloc(plen + 5);
    if (!tmp) return 0;
    memcpy(tmp, path, plen);
    memcpy(tmp + plen, ".tmp", 5); /* includes the NUL */

    FILE *f = fopen(tmp, "wb");
    if (!f) {
        free(tmp);
        return 0;
    }
    size_t len = strlen(content);
    int ok = 1;
    if (fwrite(content, 1, len, f) != len) ok = 0;
    if (ok && fflush(f) != 0) ok = 0;
    if (ok) {
#ifdef _WIN32
        if (_commit(_fileno(f)) != 0) ok = 0;
#else
        if (fsync(fileno(f)) != 0) ok = 0;
#endif
    }
    if (fclose(f) != 0) ok = 0;
    if (ok) {
#ifdef _WIN32
        remove(path); /* rename() cannot overwrite on Windows */
#endif
        if (rename(tmp, path) != 0) ok = 0;
    }
    if (!ok) remove(tmp);
    free(tmp);
    return ok;
}

static void utdb__clear_collections(UTinyDB *db)
{
    for (size_t i = 0; i < db->col_count; i++)
        ucol__free(db->collections[i]);
    db->col_count = 0;
}

#define UDB_INIT_CAP 4

void utinydb_options_default(UTinyDBOptions *opts)
{
    if (!opts) return;
    opts->pretty = 1;
    opts->auto_save = 1;
    opts->backup_on_save = 0;
    opts->read_only = 0;
    opts->auto_migrate = 0;
    opts->file_lock = 0;
    opts->codec = UTINYDB_CODEC_NONE;
    opts->passphrase = NULL;
    opts->max_file_bytes = UTINYDB_DEFAULT_MAX_FILE_BYTES;
}

/* Refresh the freshness stamp from the file's current stat. */
static void utdb__stamp_refresh(UTinyDB *db)
{
    if (!db || !db->path) {
        db->stamp_valid = 0;
        return;
    }
    struct stat st;
    if (stat(db->path, &st) != 0) {
        db->stamp_valid = 0;
        return;
    }
    db->stamp_valid = 1;
#ifdef _WIN32
    db->stamp_mtime_ns = (long long)st.st_mtime * 1000000000LL;
#else
    db->stamp_mtime_ns = (long long)st.st_mtime * 1000000000LL
        + (long long)st.st_mtim.tv_nsec;
#endif
    db->stamp_size = (long long)st.st_size;
}

/* Exclusive, non-blocking advisory lock on <path>.lock (python
 * FileLock). Returns 0 = ok (or no-op when unsupported), -1 = held
 * elsewhere. The lock file itself is left in place on release. */
static int utdb__lock_acquire(UTinyDB *db)
{
#ifndef _WIN32
    size_t plen = strlen(db->path);
    char *lp = (char *)malloc(plen + 6);
    if (!lp) return -1;
    memcpy(lp, db->path, plen);
    memcpy(lp + plen, ".lock", 6);
    int fd = open(lp, O_RDWR | O_CREAT, 0644);
    free(lp);
    if (fd < 0) return -1;
    if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
        close(fd);
        return -1;
    }
    db->lock_fd = fd;
#else
    (void)db;   /* advisory locking is POSIX-only (documented) */
#endif
    return 0;
}

static void utdb__lock_release(UTinyDB *db)
{
#ifndef _WIN32
    if (db->lock_fd >= 0) {
        flock(db->lock_fd, LOCK_UN);
        close(db->lock_fd);
        db->lock_fd = -1;
    }
#else
    (void)db;
#endif
}

UTinyDB *utinydb_open_full(const char *path, const UTinyDBOptions *opts)
{
    if (opts && opts->codec == UTINYDB_CODEC_ENCRYPT
        && (!opts->passphrase || !opts->passphrase[0])) {
        return NULL;   /* EncryptionMiddleware requires a passphrase */
    }

    UTinyDBOptions def;
    if (!opts) {
        utinydb_options_default(&def);
        opts = &def;
    }

    UTinyDB *db = (UTinyDB *)utdb__malloc(sizeof(UTinyDB));
    db->path = path ? utdb__strdup(path) : NULL;
    db->collections = (UCollection **)utdb__malloc(
        sizeof(UCollection *) * UDB_INIT_CAP);
    db->col_count = 0;
    db->col_capacity = UDB_INIT_CAP;
    db->auto_save = opts->auto_save;
    db->pretty = opts->pretty;
    db->backup_on_save = opts->backup_on_save;
    db->read_only = opts->read_only;
    db->dirty = 0;
    db->batch_depth = 0;
    db->tx_depth = 0;
    db->active_tx = NULL;
    db->max_file_bytes = opts->max_file_bytes > 0
        ? opts->max_file_bytes : UTINYDB_DEFAULT_MAX_FILE_BYTES;
    db->last_error = UTINYDB_OK;
    db->version = UTINYDB_FORMAT_VERSION;
    db->lock_fd = -1;
    db->stamp_valid = 0;
    db->stamp_mtime_ns = 0;
    db->stamp_size = 0;
    db->codec = opts->codec;
    db->passphrase = (opts->passphrase && opts->passphrase[0])
        ? utdb__strdup(opts->passphrase) : NULL;
    db->storage = NULL;
    if (opts->codec == UTINYDB_CODEC_ENCRYPT && !db->passphrase) {
#ifdef UTINYDB_THREAD_SAFE
        pthread_mutex_destroy(&db->mutex);
#endif
        utdb__free(db->collections);
        utdb__free(db->path);
        utdb__free(db);
        return NULL;
    }
    db->query_cache = NULL;
    db->meta_indexes = NULL;
    db->meta_index_count = 0;
    if (opts->file_lock && db->path) {
        if (utdb__lock_acquire(db) != 0) {
            /* python: second opener raises StorageError */
            db->last_error = UTINYDB_ERR_STORAGE;
#ifdef UTINYDB_THREAD_SAFE
            pthread_mutex_destroy(&db->mutex);
#endif
            utdb__free(db->collections);
            utdb__free(db->path);
            utdb__free(db);
            return NULL;
        }
    }
#ifdef UTINYDB_THREAD_SAFE
    pthread_mutexattr_t attr;
    pthread_mutexattr_init(&attr);
    pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&db->mutex, &attr);
    pthread_mutexattr_destroy(&attr);
#endif

    /* Load from file if it exists. A missing file yields an empty database;
       an existing but unreadable/invalid file fails open (returns NULL). */
    if (path && uio_exists(path) && uio_is_file(path)) {
        /* Size guard (never read absurd files) */
        long long fsz = (long long)uio_filesize(path);
        if (fsz > db->max_file_bytes) {
            db->last_error = UTINYDB_ERR_IO;
            utdb__clear_collections(db);
            utdb__meta_indexes_free(db);
#ifdef UTINYDB_THREAD_SAFE
            pthread_mutex_destroy(&db->mutex);
#endif
            utdb__free(db->collections);
            utdb__free(db->path);
            utdb__free(db);
            return NULL;
        }
        char *json = uio_read(path);
        if (!json) {
            db->last_error = UTINYDB_ERR_IO;
            utdb__clear_collections(db);
            utdb__meta_indexes_free(db);
#ifdef UTINYDB_THREAD_SAFE
            pthread_mutex_destroy(&db->mutex);
#endif
            utdb__free(db->collections);
            utdb__free(db->path);
            utdb__free(db);
            return NULL;
        }
        if (json[0] != '\0') {
            char *text = json;
            if (db->codec != UTINYDB_CODEC_NONE) {
                text = utdb__codec_decode(json, db->codec, db->passphrase);
                if (!text) {
                    free(json);
                    utdb__clear_collections(db);
                    utdb__meta_indexes_free(db);
#ifdef UTINYDB_THREAD_SAFE
                    pthread_mutex_destroy(&db->mutex);
#endif
                    utdb__free(db->collections);
                    utdb__free(db->path);
                    utdb__free(db);
                    return NULL;   /* cannot decode (python decode error) */
                }
            }
            if (!utinydb__json_parse(db, text)) {
                if (text != json) free(text);
                free(json);   /* uio buffer: libc free */
                utdb__clear_collections(db);
                utdb__meta_indexes_free(db);
#ifdef UTINYDB_THREAD_SAFE
                pthread_mutex_destroy(&db->mutex);
#endif
                utdb__free(db->collections);
                utdb__free(db->path);
                utdb__free(db);
                return NULL;
            }
            if (text != json) free(text);
        }
        free(json);   /* uio buffer: libc free */
        db->dirty = 0;   /* loading is not a mutation */
        utdb__stamp_refresh(db);
    }
    if (opts->auto_migrate && !utdb__auto_migrate(db)) {
        /* python auto_migrate=True: a failed/missing chain makes
         * the open itself fail */
        utinydb_close(db);
        return NULL;
    }
    return db;
}

UTinyDB *utinydb_open_opts(const char *path, int pretty, int auto_save)
{
    UTinyDBOptions o;
    utinydb_options_default(&o);
    o.pretty = pretty;
    o.auto_save = auto_save;
    return utinydb_open_full(path, &o);
}

UTinyDB *utinydb_open(const char *path)
{
    return utinydb_open_opts(path, 1, 1);
}

UTinyDB *utinydb_memory(void)
{
    return utinydb_open_opts(NULL, 1, 0);
}

long long utinydb_size(const UTinyDB *db)
{
    if (!db || !db->path) return 0;
    struct stat st;
    if (stat(db->path, &st) != 0) return 0;
    return (long long)st.st_size;
}

int utinydb_changed_externally(const UTinyDB *db)
{
    if (!db || !db->path || !db->stamp_valid) return 0;
    struct stat st;
    if (stat(db->path, &st) != 0) return 1;   /* vanished = changed */
#ifdef _WIN32
    long long mtime_ns = (long long)st.st_mtime * 1000000000LL;
#else
    long long mtime_ns = (long long)st.st_mtime * 1000000000LL
        + (long long)st.st_mtim.tv_nsec;
#endif
    return (mtime_ns != db->stamp_mtime_ns
            || (long long)st.st_size != db->stamp_size) ? 1 : 0;
}

int utinydb_close(UTinyDB *db)
{
    if (!db) return 1;
    int ok = 1;
    utdb__lock(db);
    if ((db->path || db->storage) && db->dirty && !db->read_only)
        ok = utinydb_save(db);
    utdb__clear_collections(db);
    utdb__cache_free(db);
    utdb__meta_indexes_free(db);
    utdb__lock_release(db);
    utdb__unlock(db);
#ifdef UTINYDB_THREAD_SAFE
    pthread_mutex_destroy(&db->mutex);
#endif
    utdb__free(db->collections);
    utdb__free(db->path);
    utdb__free(db->passphrase);
    utdb__free(db);
    return ok;
}

int utinydb_save(UTinyDB *db)
{
    if (!db) return 0;
    utdb__lock(db);
    if (db->read_only) {
        db->last_error = UTINYDB_ERR_READONLY;
        utdb__unlock(db);
        return 0;
    }
    if (!db->path && !db->storage) {
        /* in-memory database: nothing to persist — not an error */
        db->last_error = UTINYDB_OK;
        db->dirty = 0;
        utdb__unlock(db);
        return 1;
    }
    char *json = utinydb__json_write(db, db->pretty);
    if (!json) {
        db->last_error = UTINYDB_ERR_MEMORY;
        utdb__unlock(db);
        return 0;
    }
    int ok;
    if (db->storage) {
        /* custom backend receives the raw JSON text (codecs are
         * file-only — python codec_requires_json_storage) */
        ok = db->storage->save(db->storage->ctx, json);
        utdb__free(json);
    } else if (db->codec != UTINYDB_CODEC_NONE) {
        char *enc = utdb__codec_encode(json, db->codec, db->passphrase);
        utdb__free(json);
        if (!enc) {
            db->last_error = UTINYDB_ERR_IO;
            utdb__unlock(db);
            return 0;
        }
        ok = utdb__write_atomic(db->path, enc, db->backup_on_save);
        utdb__free(enc);
    } else {
        ok = utdb__write_atomic(db->path, json, db->backup_on_save);
        utdb__free(json);
    }
    db->last_error = ok ? UTINYDB_OK : UTINYDB_ERR_IO;
    if (ok) {
        db->dirty = 0;
        utdb__stamp_refresh(db);
    }
    utdb__unlock(db);
    return ok;
}

int utinydb_reload(UTinyDB *db)
{
    if (!db) return 0;
    utdb__lock(db);
    utdb__clear_collections(db);
    if (!db->path) {
        db->last_error = UTINYDB_OK;
        db->dirty = 0;
        utdb__unlock(db);
        return 1;
    }
    if (db->storage) {
        char *text = db->storage->load(db->storage->ctx);
        if (!text || text[0] == '\0') {
            free(text);
            /* no data → predictable empty state */
            utdb__clear_collections(db);
            utdb__cache_invalidate(db, NULL);
            db->last_error = UTINYDB_OK;
            db->dirty = 0;
            utdb__unlock(db);
            return 1;
        }
        int sok = utinydb__json_parse(db, text);
        free(text);
        if (!sok) {
            utdb__clear_collections(db);
            utdb__cache_invalidate(db, NULL);
            utdb__unlock(db);
            return 0;
        }
        db->last_error = UTINYDB_OK;
        db->dirty = 0;
        utdb__cache_invalidate(db, NULL);
        utdb__unlock(db);
        return 1;
    }
    if (!uio_exists(db->path)) {
        /* no file → empty database (documented) */
        db->last_error = UTINYDB_OK;
        db->dirty = 0;
        utdb__unlock(db);
        return 1;
    }
    char *json = uio_read(db->path);
    if (!json) {
        db->last_error = UTINYDB_ERR_IO;
        utdb__unlock(db);
        return 0;
    }
    int ok;
    if (db->codec != UTINYDB_CODEC_NONE) {
        char *text = utdb__codec_decode(json, db->codec, db->passphrase);
        free(json);
        if (!text) {
            db->last_error = UTINYDB_ERR_IO;
            utdb__unlock(db);
            return 0;
        }
        ok = utinydb__json_parse(db, text);
        free(text);
    } else {
        ok = utinydb__json_parse(db, json);
        free(json);   /* uio buffer: libc free */
    }
    if (!ok) {
        /* predictable state on failure: empty database + error code */
        utdb__clear_collections(db);
        utdb__cache_invalidate(db, NULL);
        utdb__unlock(db);
        return 0; /* last_error set by the parser */
    }
    db->last_error = UTINYDB_OK;
    db->dirty = 0;
    utdb__cache_invalidate(db, NULL);
    utdb__stamp_refresh(db);
    utdb__unlock(db);
    return 1;
}

int utinydb_export(UTinyDB *db, const char *path)
{
    /* Export NEVER changes utinydb_path() — documented. */
    if (!db) return 0;
    if (!path) {
        db->last_error = UTINYDB_ERR_NULL;
        return 0;
    }
    if (db->read_only) {
        db->last_error = UTINYDB_ERR_READONLY;
        return 0;
    }
    utdb__lock(db);
    char *json = utinydb__json_write(db, db->pretty);
    if (!json) {
        db->last_error = UTINYDB_ERR_MEMORY;
        utdb__unlock(db);
        return 0;
    }
    int ok = utdb__write_atomic(path, json, db->backup_on_save);
    utdb__free(json);
    db->last_error = ok ? UTINYDB_OK : UTINYDB_ERR_IO;
    utdb__unlock(db);
    return ok;
}

int utinydb_save_as(UTinyDB *db, const char *path)
{
    if (!db) return 0;
    if (!path) {
        db->last_error = UTINYDB_ERR_NULL;
        return 0;
    }
    if (db->read_only) {
        db->last_error = UTINYDB_ERR_READONLY;
        return 0;
    }
    utdb__lock(db);
    char *json = utinydb__json_write(db, db->pretty);
    if (!json) {
        db->last_error = UTINYDB_ERR_MEMORY;
        utdb__unlock(db);
        return 0;
    }
    int ok = utdb__write_atomic(path, json, db->backup_on_save);
    utdb__free(json);
    if (ok) {
        /* switch the current path only on success */
        utdb__free(db->path);
        db->path = utdb__strdup(path);
        db->dirty = 0;
        db->last_error = UTINYDB_OK;
    } else {
        db->last_error = UTINYDB_ERR_IO;
    }
    utdb__unlock(db);
    return ok;
}

const char *utinydb_path(const UTinyDB *db)
{
    return db ? db->path : NULL;
}

int utinydb_is_memory(const UTinyDB *db)
{
    return !db || db->path == NULL;
}

int utinydb_is_dirty(const UTinyDB *db)
{
    return db ? db->dirty : 0;
}

void utinydb_begin_batch(UTinyDB *db)
{
    if (!db) return;
    utdb__lock(db);
    db->batch_depth++;
    utdb__unlock(db);
}

int utinydb_end_batch(UTinyDB *db)
{
    if (!db) return 0;
    utdb__lock(db);
    if (db->batch_depth > 0) db->batch_depth--;
    int ok = 1;
    if (db->batch_depth == 0 && db->dirty && db->auto_save &&
        !db->read_only && db->path)
        ok = utinydb_save(db);
    utdb__unlock(db);
    return ok;
}

/* ============================================================
 * Collection access on the database
 * ============================================================ */

UCollection *utinydb_collection(UTinyDB *db, const char *name)
{
    if (!db) return NULL;
    utdb__lock(db);
    if (!ucol__valid_name(name)) {
        db->last_error = UTINYDB_ERR_INVALID;
        utdb__unlock(db);
        return NULL;
    }
    for (size_t i = 0; i < db->col_count; i++) {
        if (strcmp(db->collections[i]->name, name) == 0) {
            utdb__unlock(db);
            return db->collections[i];
        }
    }
    if (db->col_count >= db->col_capacity) {
        db->col_capacity *= 2;
        db->collections = (UCollection **)utdb__realloc(
            db->collections, sizeof(UCollection *) * db->col_capacity);
    }
    UCollection *col = ucol__new(name, db);
    db->collections[db->col_count++] = col;
    utdb__mark_dirty(db);   /* new collection must survive close() */
    utdb__unlock(db);
    return col;
}

UCollection *utinydb_get_collection(const UTinyDB *db, const char *name)
{
    if (!db || !name) return NULL;
    utdb__lock((UTinyDB *)(uintptr_t)db);   /* const cast: lock is not a logical mutation */
    UCollection *found = NULL;
    for (size_t i = 0; i < db->col_count; i++) {
        if (strcmp(db->collections[i]->name, name) == 0) {
            found = db->collections[i];
            break;
        }
    }
    utdb__unlock((UTinyDB *)(uintptr_t)db);
    return found;
}

int utinydb_has_collection(const UTinyDB *db, const char *name)
{
    return utinydb_get_collection(db, name) != NULL;
}

int utinydb_collection_names(const UTinyDB *db, const char **out, int max)
{
    if (!db || !out || max <= 0) return 0;
    utdb__lock((UTinyDB *)(uintptr_t)db);
    int n = 0;
    for (size_t i = 0; i < db->col_count && n < max; i++)
        out[n++] = db->collections[i]->name;
    utdb__unlock((UTinyDB *)(uintptr_t)db);
    return n;
}

int utinydb_drop(UTinyDB *db, const char *name)
{
    if (!db) return 0;
    if (!name) {
        db->last_error = UTINYDB_ERR_NULL;
        return 0;
    }
    utdb__lock(db);
    for (size_t i = 0; i < db->col_count; i++) {
        if (strcmp(db->collections[i]->name, name) == 0) {
            ucol__free(db->collections[i]);
            for (size_t j = i; j + 1 < db->col_count; j++)
                db->collections[j] = db->collections[j + 1];
            db->col_count--;
        utdb__cache_invalidate(db, name);
            utdb__auto_save(db);
            utdb__unlock(db);
            return 1; /* existed */
        }
    }
    utdb__unlock(db);
    return 0; /* did not exist — not an error */
}

size_t utinydb_collection_count(const UTinyDB *db)
{
    if (!db) return 0;
    utdb__lock((UTinyDB *)(uintptr_t)db);
    size_t n = db->col_count;
    utdb__unlock((UTinyDB *)(uintptr_t)db);
    return n;
}

/* ============================================================
 * File validation (without opening a database)
 * ============================================================ */

UTinyDBErr utinydb_validate_file(const char *path)
{
    if (!path) return UTINYDB_ERR_NULL;
    if (!uio_exists(path)) return UTINYDB_OK;      /* missing = valid (empty) */
    if (!uio_is_file(path)) return UTINYDB_ERR_IO;
    char *json = uio_read(path);
    if (!json) return UTINYDB_ERR_IO;
    if (json[0] == '\0') {
        free(json);   /* uio buffer: libc free */
        return UTINYDB_OK;
    }
    UTinyDB *db = utinydb_memory();   /* scratch container for the parser */
    if (!db) { free(json);   /* uio buffer: libc free */ return UTINYDB_ERR_MEMORY; }
    int ok = utinydb__json_parse(db, json);
    UTinyDBErr err = ok ? UTINYDB_OK : (UTinyDBErr)db->last_error;
    utinydb_close(db);
    free(json);   /* uio buffer: libc free */
    return err;
}

/* ============================================================ */
/* Pluggable storage backends (python StorageBase / JSONStorage  */
/* / CachingMiddleware)                                          */
/* ============================================================ */

typedef struct {
    char *path;
    int   backup;
} utdb_file_ctx;

static char *utdb__file_storage_load(void *ctx)
{
    utdb_file_ctx *fc = (utdb_file_ctx *)ctx;
    if (!fc->path || !uio_exists(fc->path)) return NULL;
    return uio_read(fc->path);   /* caller frees with free() */
}

static int utdb__file_storage_save(void *ctx, const char *json)
{
    utdb_file_ctx *fc = (utdb_file_ctx *)ctx;
    if (!fc->path) return 0;
    return utdb__write_atomic(fc->path, json, fc->backup);
}

static long long utdb__file_storage_stamp(void *ctx)
{
    utdb_file_ctx *fc = (utdb_file_ctx *)ctx;
    if (!fc->path) return 0;
    struct stat st;
    if (stat(fc->path, &st) != 0) return 0;
#ifdef _WIN32
    long long mtime_ns = (long long)st.st_mtime * 1000000000LL;
#else
    long long mtime_ns = (long long)st.st_mtime * 1000000000LL
        + (long long)st.st_mtim.tv_nsec;
#endif
    return mtime_ns ^ ((long long)st.st_size << 24);
}

static void utdb__file_storage_destroy(void *ctx)
{
    utdb_file_ctx *fc = (utdb_file_ctx *)ctx;
    utdb__free(fc->path);
    utdb__free(fc);
}

UTinyDBStorage *utinydb_storage_file(const char *path, int backup)
{
    if (!path) return NULL;
    UTinyDBStorage *st = (UTinyDBStorage *)utdb__malloc(sizeof(*st));
    utdb_file_ctx *fc = (utdb_file_ctx *)utdb__malloc(sizeof(*fc));
    fc->path = utdb__strdup(path);
    fc->backup = backup;
    st->ctx = fc;
    st->load = utdb__file_storage_load;
    st->save = utdb__file_storage_save;
    st->stamp = utdb__file_storage_stamp;
    st->destroy = utdb__file_storage_destroy;
    return st;
}

typedef struct {
    UTinyDBStorage *inner;   /* not owned (python mw.inner) */
    char           *cache;   /* owned cached JSON text or NULL */
    int             has;
    long long       cached_stamp;
} utdb_cache_ctx;

static char *utdb__cache_storage_load(void *ctx)
{
    utdb_cache_ctx *cc = (utdb_cache_ctx *)ctx;
    if (!cc->inner || !cc->inner->load) return NULL;   /* unbound */
    long long st = cc->inner->stamp ? cc->inner->stamp(cc->inner->ctx) : -1;
    if (cc->has && st == cc->cached_stamp)
        return cc->cache ? utdb__strdup(cc->cache) : NULL;
    char *data = cc->inner->load(cc->inner->ctx);
    utdb__free(cc->cache);
    cc->cache = data ? data : NULL;   /* take ownership */
    cc->has = 1;
    cc->cached_stamp = cc->inner->stamp
        ? cc->inner->stamp(cc->inner->ctx) : -1;
    return cc->cache ? utdb__strdup(cc->cache) : NULL;
}

static int utdb__cache_storage_save(void *ctx, const char *json)
{
    utdb_cache_ctx *cc = (utdb_cache_ctx *)ctx;
    if (!cc->inner || !cc->inner->save) return 0;   /* unbound */
    if (!cc->inner->save(cc->inner->ctx, json)) return 0;
    utdb__free(cc->cache);
    cc->cache = utdb__strdup(json);
    cc->has = 1;
    cc->cached_stamp = cc->inner->stamp
        ? cc->inner->stamp(cc->inner->ctx) : -1;
    return 1;
}

static long long utdb__cache_storage_stamp(void *ctx)
{
    utdb_cache_ctx *cc = (utdb_cache_ctx *)ctx;
    if (!cc->inner || !cc->inner->stamp) return -1;
    return cc->inner->stamp(cc->inner->ctx);
}

static void utdb__cache_storage_destroy(void *ctx)
{
    utdb_cache_ctx *cc = (utdb_cache_ctx *)ctx;
    utdb__free(cc->cache);
    utdb__free(cc);
}

UTinyDBStorage *utinydb_storage_caching(UTinyDBStorage *inner)
{
    UTinyDBStorage *st = (UTinyDBStorage *)utdb__malloc(sizeof(*st));
    utdb_cache_ctx *cc = (utdb_cache_ctx *)utdb__malloc(sizeof(*cc));
    cc->inner = inner;
    cc->cache = NULL;
    cc->has = 0;
    cc->cached_stamp = 0;
    st->ctx = cc;
    st->load = utdb__cache_storage_load;
    st->save = utdb__cache_storage_save;
    st->stamp = utdb__cache_storage_stamp;
    st->destroy = utdb__cache_storage_destroy;
    return st;
}

void utinydb_storage_free(UTinyDBStorage *st)
{
    if (!st) return;
    if (st->destroy) st->destroy(st->ctx);
    utdb__free(st);
}

void utinydb_storage_cache_invalidate(UTinyDBStorage *st)
{
    if (!st || st->destroy != utdb__cache_storage_destroy) return;
    utdb_cache_ctx *cc = (utdb_cache_ctx *)st->ctx;
    utdb__free(cc->cache);
    cc->cache = NULL;
    cc->has = 0;
    cc->cached_stamp = 0;
}

UTinyDB *utinydb_open_storage(const UTinyDBStorage *st,
                              const UTinyDBOptions *opts)
{
    if (!st || !st->load) return NULL;
    if (opts && opts->codec != UTINYDB_CODEC_NONE) {
        return NULL;   /* codecs are file-only (python
                        * codec_requires_json_storage) */
    }

    UTinyDBOptions def;
    if (!opts) {
        utinydb_options_default(&def);
        opts = &def;
    }

    UTinyDB *db = (UTinyDB *)utdb__malloc(sizeof(UTinyDB));
    db->path = NULL;
    db->collections = (UCollection **)utdb__malloc(
        sizeof(UCollection *) * UDB_INIT_CAP);
    db->col_count = 0;
    db->col_capacity = UDB_INIT_CAP;
    db->auto_save = opts->auto_save;
    db->pretty = opts->pretty;
    db->backup_on_save = opts->backup_on_save;
    db->read_only = opts->read_only;
    db->dirty = 0;
    db->batch_depth = 0;
    db->tx_depth = 0;
    db->active_tx = NULL;
    db->max_file_bytes = opts->max_file_bytes > 0
        ? opts->max_file_bytes : UTINYDB_DEFAULT_MAX_FILE_BYTES;
    db->last_error = UTINYDB_OK;
    db->version = UTINYDB_FORMAT_VERSION;
    db->lock_fd = -1;
    db->stamp_valid = 0;
    db->stamp_mtime_ns = 0;
    db->stamp_size = 0;
    db->codec = UTINYDB_CODEC_NONE;
    db->passphrase = NULL;
    db->storage = st;
    db->query_cache = NULL;
    db->meta_indexes = NULL;
    db->meta_index_count = 0;
#ifdef UTINYDB_THREAD_SAFE
    pthread_mutexattr_t attr;
    pthread_mutexattr_init(&attr);
    pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&db->mutex, &attr);
    pthread_mutexattr_destroy(&attr);
#endif

    char *text = st->load(st->ctx);
    if (text && text[0] != '\0') {
        if (!utinydb__json_parse(db, text)) {
            free(text);
            utdb__clear_collections(db);
            utdb__meta_indexes_free(db);
#ifdef UTINYDB_THREAD_SAFE
            pthread_mutex_destroy(&db->mutex);
#endif
            utdb__free(db->collections);
            utdb__free(db);
            return NULL;
        }
    }
    free(text);
    db->dirty = 0;

    if (opts->auto_migrate && !utdb__auto_migrate(db)) {
        /* python auto_migrate=True: a failed/missing chain makes
         * the open itself fail */
        utinydb_close(db);
        return NULL;
    }
    return db;
}
