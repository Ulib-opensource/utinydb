/* In-memory index management — python utinydb/index.py parity.
 *
 * Indexes are PERSISTED in the file's ``_meta.indexes`` registry
 * (unlike schemas, which are session-level). Keys canonicalise
 * values so int 5 and double 5.0 hash to the same key (python
 * dict-key equality); a MISSING field is a distinct key from null
 * (python _MISSING sentinel).
 *
 * UniqueError (python: UniqueError < ConstraintError) maps to
 * UTINYDB_ERR_CONSTRAINT here.
 */
#include "utinydb.h"
#include "utinydb_internal.h"

#include <stdio.h>
#include <string.h>

typedef struct {
    char *key;          /* canonical string (owned)           */
    UVec *docs;         /* UDoc* borrowed from the collection */
} UtIndexEntry;

typedef struct {
    char        **fields;      /* owned                          */
    size_t        n_fields;
    int           unique;
    UtIndexEntry *entries;
    size_t        n_entries, cap_entries;
} UtIndex;

typedef struct {
    UtIndex **idx;             /* insertion order (python dict) */
    size_t    n, cap;
} UtIndexList;

/* ---------------------------------------------------------------- */
/* canonical keys                                                    */
/* ---------------------------------------------------------------- */

static void canon_value(char **buf, size_t *len, size_t *cap,
                        const UVal *v);

static void canon_reserve(char **buf, size_t *len, size_t *cap,
                          size_t extra)
{
    if (*len + extra + 1 > *cap) {
        size_t nc = (*cap ? *cap : 64);
        while (nc < *len + extra + 1) nc *= 2;
        *buf = (char *)utdb__realloc(*buf, nc);
        *cap = nc;                      /* keep cap in sync! */
    }
}

static void canon_str(char **buf, size_t *len, size_t *cap,
                      const char *s)
{
    size_t n = strlen(s);
    canon_reserve(buf, len, cap, n + 24);
    int w = snprintf(*buf + *len, *cap - *len, "S%zu:", n);
    if (w > 0) *len += (size_t)w;
    memcpy(*buf + *len, s, n);
    *len += n;
    (*buf)[*len] = '\0';
}

static void canon_value(char **buf, size_t *len, size_t *cap,
                        const UVal *v)
{
    switch (v->type) {
    case UTDB_NULL:
        canon_reserve(buf, len, cap, 2);
        (*buf)[(*len)++] = 'N';
        (*buf)[*len] = '\0';
        break;
    case UTDB_BOOL:
        canon_reserve(buf, len, cap, 2);
        (*buf)[(*len)++] = v->bool_val ? 'T' : 'F';
        (*buf)[*len] = '\0';
        break;
    case UTDB_INT:
    case UTDB_DOUBLE: {
        /* python: int/float keys unify — canonicalise as double */
        double d = (v->type == UTDB_INT) ? (double)v->int_val
                                         : v->dbl_val;
        char tmp[40];
        int w = snprintf(tmp, sizeof(tmp), "D%.17g", d);
        if (w < 0) w = 0;
        canon_reserve(buf, len, cap, (size_t)w + 1);
        memcpy(*buf + *len, tmp, (size_t)w);
        *len += (size_t)w;
        (*buf)[*len] = '\0';
        break;
    }
    case UTDB_STRING:
        canon_str(buf, len, cap, v->str_val);
        break;
    case UTDB_OBJECT: {
        canon_reserve(buf, len, cap, 2);
        (*buf)[(*len)++] = 'O';
        (*buf)[*len] = '\0';
        for (size_t i = 0; i < v->obj_val->count; i++) {
            const UField *f = &v->obj_val->fields[i];
            canon_str(buf, len, cap, f->key);
            canon_value(buf, len, cap, &f->value);
        }
        canon_reserve(buf, len, cap, 2);
        (*buf)[(*len)++] = 'o';
        (*buf)[*len] = '\0';
        break;
    }
    case UTDB_ARRAY: {
        canon_reserve(buf, len, cap, 2);
        (*buf)[(*len)++] = 'A';
        (*buf)[*len] = '\0';
        for (int i = 0; i < uvec_size(v->arr_val); i++)
            canon_value(buf, len, cap,
                        (const UVal *)uvec_get(v->arr_val, i));
        canon_reserve(buf, len, cap, 2);
        (*buf)[(*len)++] = 'a';
        (*buf)[*len] = '\0';
        break;
    }
    }
}

/* python _resolve: dot paths walk into OBJECTS only; a missing
 * path yields the MISSING sentinel (distinct from null). */
static int resolve_value(const UDoc *doc, const char *field,
                         const UVal **out)
{
    const UDoc *cur = doc;
    const char *p = field;
    for (;;) {
        const char *dot = strchr(p, '.');
        size_t n = dot ? (size_t)(dot - p) : strlen(p);
        const UField *f = NULL;
        for (size_t i = 0; i < cur->count; i++) {
            if (strlen(cur->fields[i].key) == n &&
                memcmp(cur->fields[i].key, p, n) == 0) {
                f = &cur->fields[i];
                break;
            }
        }
        if (!f) return 0;                    /* MISSING */
        if (!dot) {
            *out = &f->value;
            return 1;
        }
        if (f->value.type != UTDB_OBJECT) return 0;  /* MISSING */
        cur = f->value.obj_val;
        p = dot + 1;
    }
}

/* Canonical key for one doc on this index. Caller frees. */
static char *index_key(const UtIndex *ix, const UDoc *doc)
{
    char *buf = NULL;
    size_t len = 0, cap = 0;
    canon_reserve(&buf, &len, &cap, 8);
    buf[0] = '\0';
    for (size_t i = 0; i < ix->n_fields; i++) {
        if (i > 0) {
            canon_reserve(&buf, &len, &cap, 2);
            buf[len++] = '\x1E';
            buf[len] = '\0';
        }
        const UVal *v = NULL;
        if (resolve_value(doc, ix->fields[i], &v)) {
            canon_value(&buf, &len, &cap, v);
        } else {
            canon_reserve(&buf, &len, &cap, 2);
            buf[len++] = 'M';                /* MISSING sentinel */
            buf[len] = '\0';
        }
    }
    return buf;
}

/* ---------------------------------------------------------------- */
/* entries                                                           */
/* ---------------------------------------------------------------- */

static UtIndexEntry *entry_find(UtIndex *ix, const char *key)
{
    for (size_t i = 0; i < ix->n_entries; i++)
        if (strcmp(ix->entries[i].key, key) == 0)
            return &ix->entries[i];
    return NULL;
}

/* Add a doc. Returns 0 ok, -1 unique violation (nothing appended
 * to THIS index — python add raises first). */
static int index_add(UtIndex *ix, UDoc *doc)
{
    char *key = index_key(ix, doc);
    UtIndexEntry *e = entry_find(ix, key);
    if (ix->unique && e && uvec_size(e->docs) > 0) {
        utdb__free(key);
        return -1;
    }
    if (!e) {
        if (ix->n_entries == ix->cap_entries) {
            ix->cap_entries = ix->cap_entries ? ix->cap_entries * 2 : 8;
            ix->entries = (UtIndexEntry *)utdb__realloc(
                ix->entries, sizeof(UtIndexEntry) * ix->cap_entries);
        }
        e = &ix->entries[ix->n_entries++];
        e->key = key;                       /* takes ownership */
        e->docs = uvec_new(sizeof(UDoc *));
    } else {
        utdb__free(key);
    }
    uvec_add(e->docs, &doc);
    return 0;
}

/* Remove a doc (identity or _id — python remove semantics). */
static void index_remove(UtIndex *ix, UDoc *doc)
{
    char *key = index_key(ix, doc);
    UtIndexEntry *e = entry_find(ix, key);
    utdb__free(key);
    if (!e) return;
    for (int i = uvec_size(e->docs) - 1; i >= 0; i--) {
        UDoc *d = *(UDoc **)uvec_get(e->docs, i);
        if (d == doc || d->_id == doc->_id)
            uvec_remove_fast(e->docs, i);   /* swap-remove */
    }
    if (uvec_size(e->docs) == 0) {
        uvec_free(e->docs);
        utdb__free(e->key);
        size_t pos = (size_t)(e - ix->entries);
        memmove(&ix->entries[pos], &ix->entries[pos + 1],
                sizeof(UtIndexEntry) * (ix->n_entries - pos - 1));
        ix->n_entries--;
    }
}

static void index_clear(UtIndex *ix)
{
    for (size_t i = 0; i < ix->n_entries; i++) {
        uvec_free(ix->entries[i].docs);
        utdb__free(ix->entries[i].key);
    }
    ix->n_entries = 0;
}

/* Rebuild from the collection's docs. Returns 0, or -1 on a unique
 * violation (partial rebuild, like python). */
static int index_rebuild(UtIndex *ix, UCollection *col)
{
    index_clear(ix);
    for (size_t i = 0; i < col->count; i++)
        if (index_add(ix, col->docs[i]) != 0) return -1;
    return 0;
}

static void index_free(UtIndex *ix)
{
    if (!ix) return;
    index_clear(ix);
    utdb__free(ix->entries);
    for (size_t i = 0; i < ix->n_fields; i++) utdb__free(ix->fields[i]);
    utdb__free(ix->fields);
    utdb__free(ix);
}

void utdb__indexes_free(UCollection *col)
{
    UtIndexList *L = (UtIndexList *)col->indexes;
    if (!L) return;
    for (size_t i = 0; i < L->n; i++) index_free(L->idx[i]);
    utdb__free(L->idx);
    utdb__free(L);
    col->indexes = NULL;
}

static UtIndexList *indexes_ensure(UCollection *col)
{
    if (!col->indexes) {
        UtIndexList *L = (UtIndexList *)utdb__malloc(sizeof(UtIndexList));
        memset(L, 0, sizeof(*L));
        col->indexes = L;
    }
    return (UtIndexList *)col->indexes;
}

static UtIndex *find_index(UtIndexList *L, const char *const *fields,
                           size_t n)
{
    for (size_t i = 0; i < L->n; i++) {
        UtIndex *ix = L->idx[i];
        if (ix->n_fields != n) continue;
        int same = 1;
        for (size_t j = 0; j < n; j++)
            if (strcmp(ix->fields[j], fields[j]) != 0) { same = 0; break; }
        if (same) return ix;
    }
    return NULL;
}

static int index_rebuild_or_fail(UCollection *col, UtIndex *ix,
                                 UtIndexList *L, size_t slot)
{
    if (index_rebuild(ix, col) == 0) return 0;
    /* python: rebuild raises UniqueError and the index is NOT
     * stored (self._indexes[key] = idx comes after rebuild). */
    if (L->idx[slot] == ix) {
        memmove(&L->idx[slot], &L->idx[slot + 1],
                sizeof(UtIndex *) * (L->n - slot - 1));
        L->n--;
    }
    index_free(ix);
    if (col->db) col->db->last_error = UTINYDB_ERR_CONSTRAINT;
    return -1;
}

static UtIndex *index_create(UCollection *col, const char *const *fields,
                             size_t n, int unique)
{
    if (!col || !fields || n == 0) return NULL;
    UtIndexList *L = indexes_ensure(col);
    UtIndex *ix = (UtIndex *)utdb__malloc(sizeof(UtIndex));
    memset(ix, 0, sizeof(*ix));
    ix->unique = unique;
    ix->n_fields = n;
    ix->fields = (char **)utdb__malloc(sizeof(char *) * n);
    for (size_t j = 0; j < n; j++) ix->fields[j] = utdb__strdup(fields[j]);

    UtIndex *old = find_index(L, fields, n);
    if (old) {
        /* re-create replaces in place (python dict overwrite keeps
         * insertion position) */
        for (size_t i = 0; i < L->n; i++)
            if (L->idx[i] == old) {
                index_free(old);
                L->idx[i] = ix;
                if (index_rebuild(ix, col) != 0) {
                    /* replaced already — python would raise after
                     * rebuild of the NEW object; the old one is
                     * gone either way. Keep python's outcome: fail
                     * and leave no index (undo the slot). */
                    memmove(&L->idx[i], &L->idx[i + 1],
                            sizeof(UtIndex *) * (L->n - i - 1));
                    L->n--;
                    index_free(ix);
                    if (col->db)
                        col->db->last_error = UTINYDB_ERR_CONSTRAINT;
                    return NULL;
                }
                return ix;
            }
    }
    if (L->n == L->cap) {
        L->cap = L->cap ? L->cap * 2 : 4;
        L->idx = (UtIndex **)utdb__realloc(L->idx,
                                           sizeof(UtIndex *) * L->cap);
    }
    L->idx[L->n++] = ix;
    if (index_rebuild_or_fail(col, ix, L, L->n - 1) != 0) return NULL;
    return ix;
}

/* ---------------------------------------------------------------- */
/* public API                                                        */
/* ---------------------------------------------------------------- */

int ucol_create_index(UCollection *col, const char *const *fields,
                      size_t n)
{
    if (!col || !fields || n == 0) {
        if (col && col->db) col->db->last_error = UTINYDB_ERR_NULL;
        return -1;
    }
    UCOL_LOCK(col);
    UtIndex *ix = index_create(col, fields, n, 0);
    UCOL_UNLOCK(col);
    return ix ? 0 : -1;
}

int ucol_create_unique_index(UCollection *col, const char *const *fields,
                             size_t n)
{
    if (!col || !fields || n == 0) {
        if (col && col->db) col->db->last_error = UTINYDB_ERR_NULL;
        return -1;
    }
    UCOL_LOCK(col);
    UtIndex *ix = index_create(col, fields, n, 1);
    UCOL_UNLOCK(col);
    return ix ? 0 : -1;   /* -1 + ERR_CONSTRAINT = python UniqueError */
}

int ucol_drop_index(UCollection *col, const char *const *fields,
                    size_t n)
{
    if (!col || !fields || n == 0) {
        if (col && col->db) col->db->last_error = UTINYDB_ERR_NULL;
        return -1;
    }
    UCOL_LOCK(col);
    UtIndexList *L = (UtIndexList *)col->indexes;
    if (L) {
        UtIndex *ix = find_index(L, fields, n);
        if (ix) {
            for (size_t i = 0; i < L->n; i++)
                if (L->idx[i] == ix) {
                    index_free(ix);
                    memmove(&L->idx[i], &L->idx[i + 1],
                            sizeof(UtIndex *) * (L->n - i - 1));
                    L->n--;
                    break;
                }
        }
    }
    UCOL_UNLOCK(col);
    return 0;
}

size_t ucol_indexes(const UCollection *col, UIndexInfo *out, size_t cap)
{
    const UtIndexList *L = col ? (const UtIndexList *)col->indexes : NULL;
    if (!L) return 0;
    for (size_t i = 0; i < L->n && i < cap; i++) {
        out[i].fields = (const char *const *)L->idx[i]->fields;
        out[i].n_fields = L->idx[i]->n_fields;
        out[i].unique = L->idx[i]->unique;
    }
    return L->n;
}

/* ---------------------------------------------------------------- */
/* maintenance (called by utinydb.c / ops)                           */
/* ---------------------------------------------------------------- */

/* Insert path: unique indexes first (python raises before storing
 * the doc), then the doc, then non-unique indexes. Returns 0 or
 * -1 (unique violation, ERR_CONSTRAINT). */
int utdb__indexes_before_insert(UCollection *col, UDoc *doc)
{
    UtIndexList *L = (UtIndexList *)col->indexes;
    if (!L) return 0;
    for (size_t i = 0; i < L->n; i++)
        if (L->idx[i]->unique && index_add(L->idx[i], doc) != 0) {
            if (col->db) col->db->last_error = UTINYDB_ERR_CONSTRAINT;
            return -1;
        }
    return 0;
}

void utdb__indexes_after_insert(UCollection *col, UDoc *doc)
{
    UtIndexList *L = (UtIndexList *)col->indexes;
    if (!L) return;
    for (size_t i = 0; i < L->n; i++)
        if (!L->idx[i]->unique) index_add(L->idx[i], doc);
}

void utdb__indexes_remove(UCollection *col, UDoc *doc)
{
    UtIndexList *L = (UtIndexList *)col->indexes;
    if (!L) return;
    for (size_t i = 0; i < L->n; i++) index_remove(L->idx[i], doc);
}

void utdb__indexes_clear(UCollection *col)
{
    UtIndexList *L = (UtIndexList *)col->indexes;
    if (!L) return;
    for (size_t i = 0; i < L->n; i++) index_clear(L->idx[i]);
}

/* After a commit: rebuild everything (python _rebuild_indexes).
 * Returns 0 or -1 on a unique violation (docs stay committed —
 * python raises after the commit too). */
int utdb__indexes_rebuild(UCollection *col)
{
    UtIndexList *L = (UtIndexList *)col->indexes;
    if (!L) return 0;
    for (size_t i = 0; i < L->n; i++)
        if (index_rebuild(L->idx[i], col) != 0) {
            if (col->db) col->db->last_error = UTINYDB_ERR_CONSTRAINT;
            return -1;
        }
    return 0;
}

/* ---------------------------------------------------------------- */
/* find acceleration (python _find_raw index usage)                  */
/* ---------------------------------------------------------------- */

/* Build the lookup key from CONDITION values (python: cond value
 * directly; a condition never holds MISSING). Returns NULL when a
 * condition key is absent (caller: full scan). */
static char *cond_key(const UtIndex *ix, const UDoc *cond)
{
    char *buf = NULL;
    size_t len = 0, cap = 0;
    canon_reserve(&buf, &len, &cap, 8);
    buf[0] = '\0';
    for (size_t i = 0; i < ix->n_fields; i++) {
        if (i > 0) {
            canon_reserve(&buf, &len, &cap, 2);
            buf[len++] = '\x1E';
            buf[len] = '\0';
        }
        const UField *f = NULL;
        for (size_t j = 0; j < cond->count; j++)
            if (strcmp(cond->fields[j].key, ix->fields[i]) == 0) {
                f = &cond->fields[j];
                break;
            }
        if (!f) {
            utdb__free(buf);
            return NULL;
        }
        canon_value(&buf, &len, &cap, &f->value);
    }
    return buf;
}

/* Returns 1 and fills *out (BORROWED entry vector — caller only
 * iterates) when an index answers `cond`; 0 = full scan.
 * The caller always re-filters with matches() (python does the
 * same for single-field; filtering composite hits too is a no-op
 * because key equality implies the match). */
int utdb__index_lookup(UCollection *col, const UDoc *cond, UVec **out)
{
    UtIndexList *L = (UtIndexList *)col->indexes;
    if (!L || !cond || cond->count == 0) return 0;
    *out = NULL;

    /* 1) single-field index == the only condition key            */
    if (cond->count == 1) {
        for (size_t i = 0; i < L->n; i++) {
            UtIndex *ix = L->idx[i];
            if (ix->n_fields != 1 ||
                strcmp(ix->fields[0], cond->fields[0].key) != 0)
                continue;
            char *key = cond_key(ix, cond);
            if (!key) return 0;
            UtIndexEntry *e = entry_find(ix, key);
            utdb__free(key);
            *out = e ? e->docs : NULL;
            return 1;
        }
    }

    /* 2) composite: sorted(cond keys) == declared order, or the
     *    same field set in any order                            */
    {
        size_t n = cond->count;
        const char **keys = (const char **)utdb__malloc(
            sizeof(char *) * (n ? n : 1));
        for (size_t i = 0; i < n; i++) keys[i] = cond->fields[i].key;
        for (size_t i = 1; i < n; i++) {          /* insertion sort */
            const char *v = keys[i];
            size_t j = i;
            while (j > 0 && strcmp(keys[j - 1], v) > 0) {
                keys[j] = keys[j - 1];
                j--;
            }
            keys[j] = v;
        }
        char joined[512];
        size_t off = 0;
        joined[0] = '\0';
        for (size_t i = 0; i < n && off + 1 < sizeof(joined); i++) {
            if (i > 0 && off + 1 < sizeof(joined)) joined[off++] = ',';
            size_t k = strlen(keys[i]);
            if (off + k + 1 >= sizeof(joined)) break;
            memcpy(joined + off, keys[i], k);
            off += k;
        }
        joined[off] = '\0';

        int answered = 0;
        for (size_t i = 0; i < L->n && !answered; i++) {
            UtIndex *ix = L->idx[i];
            if (ix->n_fields < 2) continue;
            /* declared-order string */
            char decl[512];
            size_t doff = 0;
            decl[0] = '\0';
            for (size_t j = 0; j < ix->n_fields; j++) {
                if (j > 0 && doff + 1 < sizeof(decl)) decl[doff++] = ',';
                size_t k = strlen(ix->fields[j]);
                if (doff + k + 1 >= sizeof(decl)) { doff = 0; break; }
                memcpy(decl + doff, ix->fields[j], k);
                doff += k;
            }
            decl[doff] = '\0';
            int exact = (doff > 0 && strcmp(decl, joined) == 0);
            int same_set = 0;
            if (!exact && ix->n_fields == n) {
                same_set = 1;
                for (size_t a = 0; a < n && same_set; a++) {
                    int found = 0;
                    for (size_t b = 0; b < ix->n_fields; b++)
                        if (strcmp(ix->fields[b], keys[a]) == 0) {
                            found = 1;
                            break;
                        }
                    if (!found) same_set = 0;
                }
            }
            if (exact || same_set) {
                char *key = cond_key(ix, cond);
                if (!key) { utdb__free(keys); return 0; }
                UtIndexEntry *e = entry_find(ix, key);
                utdb__free(key);
                *out = e ? e->docs : NULL;
                answered = 1;
            }
        }
        utdb__free(keys);
        if (answered) return 1;
    }
    return 0;
}

/* ---------------------------------------------------------------- */
/* persistence (meta.indexes)                                        */
/* ---------------------------------------------------------------- */

/* Return this collection's index-spec array as a malloc'd JSON
 * string ("[]" when empty). Caller frees with utdb__free. */
char *utdb__indexes_json(const UCollection *col, int pretty,
                         int indent)
{
    const UtIndexList *L = (const UtIndexList *)col->indexes;
    size_t cap = 256, off = 0;
    char *buf = (char *)utdb__malloc(cap);
#define GROW(extra)                                                     \
    do {                                                                \
        while (off + (extra) + 1 > cap) {                               \
            cap *= 2;                                                   \
            buf = (char *)utdb__realloc(buf, cap);                      \
        }                                                               \
    } while (0)
#define APPEND(s, n)                                                    \
    do {                                                                \
        size_t _n = (n);                                                \
        GROW(_n);                                                       \
        memcpy(buf + off, (s), _n);                                     \
        off += _n;                                                      \
    } while (0)
    APPEND("[", 1);
    size_t written = 0;
    if (L) {
        for (size_t i = 0; i < L->n; i++) {
            if (written++) APPEND(",", 1);
            if (pretty) {
                APPEND("\n", 1);
                for (int k = 0; k < indent + 1; k++) APPEND("  ", 2);
            }
            APPEND("{\"fields\": [", 12);
            for (size_t j = 0; j < L->idx[i]->n_fields; j++) {
                if (j) APPEND(", ", 2);
                char q[512];
                int w = snprintf(q, sizeof(q), "\"%s\"",
                                 L->idx[i]->fields[j]);
                if (w > 0) APPEND(q, (size_t)w);
            }
            APPEND("], \"unique\": ", 13);
            if (L->idx[i]->unique) APPEND("true", 4);
            else APPEND("false", 5);
            APPEND("}", 1);
        }
    }
    if (pretty && written) {
        APPEND("\n", 1);
        for (int k = 0; k < indent; k++) APPEND("  ", 2);
    }
    APPEND("]", 1);
#undef APPEND
#undef GROW
    buf[off] = '\0';
    return buf;
}

/* ---------------------------------------------------------------- */
/* load-time meta registry + restore                                 */
/* ---------------------------------------------------------------- */

typedef struct {
    char  *name;
    char **fields;
    size_t n_fields;
    int    unique;
} UtMetaCol;

int utdb__meta_index_add(UTinyDB *db, const char *collection,
                         char **fields, size_t n_fields, int unique)
{
    if (!db || !collection || !fields || n_fields == 0) return -1;
    UtMetaCol *arr = (UtMetaCol *)db->meta_indexes;
    size_t n = db->meta_index_count;
    arr = (UtMetaCol *)utdb__realloc(arr, sizeof(UtMetaCol) * (n + 1));
    db->meta_indexes = arr;
    UtMetaCol *m = &arr[n];
    m->name = utdb__strdup(collection);
    m->fields = fields;          /* takes ownership */
    m->n_fields = n_fields;
    m->unique = unique;
    db->meta_index_count = n + 1;
    return 0;
}

void utdb__meta_indexes_free(UTinyDB *db)
{
    if (!db || !db->meta_indexes) return;
    UtMetaCol *arr = (UtMetaCol *)db->meta_indexes;
    for (size_t i = 0; i < db->meta_index_count; i++) {
        utdb__free(arr[i].name);
        for (size_t j = 0; j < arr[i].n_fields; j++)
            utdb__free(arr[i].fields[j]);
        utdb__free(arr[i].fields);
    }
    utdb__free(arr);
    db->meta_indexes = NULL;
    db->meta_index_count = 0;
}

/* Rebuild every collection's declared indexes from the loaded
 * _meta.indexes (python Collection._restore_indexes — eager, so a
 * unique violation in the file surfaces at open as ConstraintError). */
void utdb__indexes_restore(UTinyDB *db)
{
    if (!db || !db->meta_indexes) return;
    UtMetaCol *arr = (UtMetaCol *)db->meta_indexes;
    for (size_t i = 0; i < db->meta_index_count; i++) {
        UCollection *col = utinydb_get_collection(db, arr[i].name);
        if (!col) continue;
        const char *fields[16];
        size_t n = arr[i].n_fields < 16 ? arr[i].n_fields : 16;
        for (size_t j = 0; j < n; j++) fields[j] = arr[i].fields[j];
        int rc = arr[i].unique
            ? ucol_create_unique_index(col, fields, n)
            : ucol_create_index(col, fields, n);
        if (rc != 0) {
            /* python: UniqueError propagates out of the open
             * (ConstraintError) — signal the caller via
             * last_error (already set) and keep the failure. */
            db->last_error = UTINYDB_ERR_CONSTRAINT;
        }
    }
    utdb__meta_indexes_free(db);
}
