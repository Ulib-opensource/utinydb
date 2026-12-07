/*
 * uquery.c — Query engine: comparison operators, DNF groups,
 * sorted/limited/projected results (UResult).
 */

#include "utinydb_internal.h"

#include <stddef.h>

/* ============================================================
 * Query structure
 * ============================================================ */

typedef struct {
    UQOp  op;
    char *field;     /* owned */
    UVal  value;     /* owned (deep) */
} UQCond;

typedef struct {
    UQCond *conds;
    size_t  count;
    size_t  capacity;
} UQGroup;

struct UQuery {
    UQGroup *groups;
    size_t   count;
    size_t   capacity;
    size_t   current;   /* index of the group uq_add_* appends to */
};

/* ============================================================
 * Builder
 * ============================================================ */

UQuery *uq_new(void)
{
    UQuery *q = (UQuery *)utdb__malloc(sizeof(UQuery));
    q->groups = (UQGroup *)utdb__malloc(sizeof(UQGroup) * 4);
    q->count = 0;
    q->capacity = 4;
    q->current = 0;
    /* one empty group = "match everything" (vacuous AND) */
    q->groups[0].conds = NULL;
    q->groups[0].count = 0;
    q->groups[0].capacity = 0;
    q->count = 1;
    return q;
}

static void uq__free_group(UQGroup *g)
{
    for (size_t i = 0; i < g->count; i++) {
        utdb__free(g->conds[i].field);
        uval_free(&g->conds[i].value);
    }
    utdb__free(g->conds);
    g->conds = NULL;
    g->count = 0;
    g->capacity = 0;
}

void uq_free(UQuery *q)
{
    if (!q) return;
    for (size_t i = 0; i < q->count; i++)
        uq__free_group(&q->groups[i]);
    utdb__free(q->groups);
    utdb__free(q);
}

void uq_clear(UQuery *q)
{
    if (!q) return;
    for (size_t i = 0; i < q->count; i++)
        uq__free_group(&q->groups[i]);
    q->count = 0;
    q->current = 0;
    q->groups[0].conds = NULL;
    q->groups[0].count = 0;
    q->groups[0].capacity = 0;
    q->count = 1;
}

int uq_group(UQuery *q)
{
    if (!q) return 0;
    if (q->count >= q->capacity) {
        q->capacity *= 2;
        q->groups = (UQGroup *)utdb__realloc(q->groups,
                                             sizeof(UQGroup) * q->capacity);
    }
    UQGroup *g = &q->groups[q->count++];
    g->conds = NULL;
    g->count = 0;
    g->capacity = 0;
    q->current = q->count - 1;
    return 1;
}

static int uq__add(UQuery *q, UQOp op, const char *field, UVal value)
{
    if (!q || !field) {
        uval_free(&value);
        return 0;
    }
    if (q->count == 0) {
        if (!uq_group(q)) { uval_free(&value); return 0; }
    }
    UQGroup *g = &q->groups[q->current];
    if (g->count >= g->capacity) {
        size_t cap = g->capacity ? g->capacity * 2 : 4;
        g->capacity = cap;
        g->conds = (UQCond *)utdb__realloc(g->conds,
                                           sizeof(UQCond) * cap);
    }
    UQCond *c = &g->conds[g->count++];
    c->op = op;
    c->field = utdb__strdup(field);
    c->value = value;   /* ownership taken */
    return 1;
}

int uq_add_int(UQuery *q, UQOp op, const char *field, long long v)
{
    return uq__add(q, op, field, uval_int(v));
}

int uq_add_dbl(UQuery *q, UQOp op, const char *field, double v)
{
    return uq__add(q, op, field, uval_dbl(v));
}

int uq_add_str(UQuery *q, UQOp op, const char *field, const char *v)
{
    return uq__add(q, op, field, uval_str(v));
}

int uq_add_bool(UQuery *q, UQOp op, const char *field, int v)
{
    return uq__add(q, op, field, uval_bool(v));
}

int uq_add_null(UQuery *q, UQOp op, const char *field)
{
    return uq__add(q, op, field, uval_null());
}

/* ============================================================
 * Matching
 * ============================================================ */

static int uq__numeric(const UVal *v, double *out)
{
    if (v->type == UTDB_INT) { *out = (double)v->int_val; return 1; }
    if (v->type == UTDB_DOUBLE) { *out = v->dbl_val; return 1; }
    return 0;
}

static int uq__cond_match(const UQCond *c, const UDoc *doc)
{
    if (!doc) return 0;
    const UField *f = NULL;
    for (size_t i = 0; i < doc->count; i++) {
        if (strcmp(doc->fields[i].key, c->field) == 0) {
            f = &doc->fields[i];
            break;
        }
    }

    if (c->op == UQ_EXISTS)
        return f != NULL;
    if (!f) return 0;   /* all other ops require the field (documented) */

    switch (c->op) {
        case UQ_EQ:
            return uval_eq(&f->value, &c->value);
        case UQ_NE:
            return !uval_eq(&f->value, &c->value);
        case UQ_GT: case UQ_GTE: case UQ_LT: case UQ_LTE: {
            double a, b;
            if (uq__numeric(&f->value, &a) && uq__numeric(&c->value, &b)) {
                switch (c->op) {
                    case UQ_GT:  return a >  b;
                    case UQ_GTE: return a >= b;
                    case UQ_LT:  return a <  b;
                    case UQ_LTE: return a <= b;
                    default: break;
                }
            }
            if (f->value.type == UTDB_STRING && c->value.type == UTDB_STRING) {
                int r = strcmp(f->value.str_val ? f->value.str_val : "",
                               c->value.str_val ? c->value.str_val : "");
                switch (c->op) {
                    case UQ_GT:  return r >  0;
                    case UQ_GTE: return r >= 0;
                    case UQ_LT:  return r <  0;
                    case UQ_LTE: return r <= 0;
                    default: break;
                }
            }
            return 0;   /* type mismatch: never matches (documented) */
        }
        case UQ_CONTAINS:
            if (f->value.type != UTDB_STRING || c->value.type != UTDB_STRING)
                return 0;
            if (!f->value.str_val || !c->value.str_val) return 0;
            return strstr(f->value.str_val, c->value.str_val) != NULL;
        case UQ_STARTS:
            if (f->value.type != UTDB_STRING || c->value.type != UTDB_STRING)
                return 0;
            if (!f->value.str_val || !c->value.str_val) return 0;
            {
                size_t cl = strlen(c->value.str_val);
                return strncmp(f->value.str_val, c->value.str_val, cl) == 0;
            }
        case UQ_ENDS:
            if (f->value.type != UTDB_STRING || c->value.type != UTDB_STRING)
                return 0;
            if (!f->value.str_val || !c->value.str_val) return 0;
            {
                size_t fl = strlen(f->value.str_val);
                size_t cl = strlen(c->value.str_val);
                if (cl > fl) return 0;
                return strcmp(f->value.str_val + (fl - cl),
                              c->value.str_val) == 0;
            }
        case UQ_EXISTS:
        default:
            return f != NULL;
    }
}

int uq_matches(const UQuery *q, const UDoc *doc)
{
    if (!q) return 1;                 /* NULL query matches everything */
    if (q->count == 0) return 0;
    for (size_t g = 0; g < q->count; g++) {
        const UQGroup *grp = &q->groups[g];
        int all = 1;
        for (size_t i = 0; i < grp->count; i++) {
            if (!uq__cond_match(&grp->conds[i], doc)) {
                all = 0;
                break;
            }
        }
        if (all) return 1;            /* any OR-group fully matching wins */
    }
    return 0;
}

void uq_opts_default(UQOpts *opts)
{
    if (!opts) return;
    opts->limit = -1;
    opts->offset = 0;
    opts->sort_field = NULL;
    opts->sort_desc = 0;
    opts->proj = NULL;
    opts->proj_count = 0;
}

/* ============================================================
 * Sorting — total order, deterministic (_id tiebreak), merge sort
 * ============================================================ */

static int uq__val_rank(const UVal *v)
{
    switch (v->type) {
        case UTDB_NULL:   return 0;
        case UTDB_BOOL:   return 1;
        case UTDB_INT:
        case UTDB_DOUBLE: return 2;
        case UTDB_STRING: return 3;
        case UTDB_ARRAY:  return 4;
        case UTDB_OBJECT: return 5;
    }
    return 0;
}

/* Cross-type total order: missing/NULL < bool < numbers < string < array
 * < object; ints and doubles compare numerically. Never fails. */
static int uq__val_cmp(const UVal *a, const UVal *b)
{
    int ra = uq__val_rank(a);
    int rb = uq__val_rank(b);
    if (ra != rb) return ra < rb ? -1 : 1;
    switch (a->type) {
        case UTDB_NULL: return 0;
        case UTDB_BOOL: {
            int x = a->bool_val ? 1 : 0;
            int y = b->bool_val ? 1 : 0;
            return x == y ? 0 : (x < y ? -1 : 1);
        }
        case UTDB_INT:
        case UTDB_DOUBLE: {
            double x = 0, y = 0;
            uq__numeric(a, &x);
            uq__numeric(b, &y);
            return x < y ? -1 : (x > y ? 1 : 0);
        }
        case UTDB_STRING: {
            const char *x = a->str_val ? a->str_val : "";
            const char *y = b->str_val ? b->str_val : "";
            return strcmp(x, y);
        }
        default: return 0;   /* arrays/objects: tie, broken by _id */
    }
}

static const UVal *uq__doc_field_val(const UDoc *doc, const char *field,
                                     UVal *scratch)
{
    if (!doc || !field) { *scratch = uval_null(); return scratch; }
    for (size_t i = 0; i < doc->count; i++) {
        if (strcmp(doc->fields[i].key, field) == 0)
            return &doc->fields[i].value;
    }
    *scratch = uval_null();   /* missing field sorts first */
    return scratch;
}

static int uq__doc_cmp(const UDoc *a, const UDoc *b,
                       const char *field, int desc)
{
    UVal sa, sb;
    const UVal *va = uq__doc_field_val(a, field, &sa);
    const UVal *vb = uq__doc_field_val(b, field, &sb);
    int c = uq__val_cmp(va, vb);
    if (c == 0) {
        /* deterministic tiebreak on _id */
        int ia = a ? a->_id : 0;
        int ib = b ? b->_id : 0;
        c = ia < ib ? -1 : (ia > ib ? 1 : 0);
    }
    return desc ? -c : c;
}

/* Stable-enough top-down merge sort on a doc pointer array. */
static void uq__msort(UDoc **arr, UDoc **tmp, size_t n,
                      const char *field, int desc)
{
    if (n < 2) return;
    size_t mid = n / 2;
    uq__msort(arr, tmp, mid, field, desc);
    uq__msort(arr + mid, tmp, n - mid, field, desc);

    size_t i = 0, j = mid, k = 0;
    while (i < mid && j < n) {
        if (uq__doc_cmp(arr[i], arr[j], field, desc) <= 0)
            tmp[k++] = arr[i++];
        else
            tmp[k++] = arr[j++];
    }
    while (i < mid) tmp[k++] = arr[i++];
    while (j < n) tmp[k++] = arr[j++];
    for (size_t x = 0; x < n; x++) arr[x] = tmp[x];
}

/* ============================================================
 * UResult
 * ============================================================ */

struct UResult {
    UVec *docs;    /* elements: UDoc* */
    int   owned;   /* 1 = docs are clones owned by this result */
    int   err;     /* UTinyDBErr */
};

static UResult *ures__new(int owned, int err)
{
    UResult *r = (UResult *)utdb__malloc(sizeof(UResult));
    r->docs = uvec_new(sizeof(UDoc *));
    r->owned = owned;
    r->err = err;
    return r;
}

void uresult_free(UResult *r)
{
    if (!r) return;
    if (r->owned && r->docs) {
        for (int i = 0; i < uvec_size(r->docs); i++)
            udoc_free(*(UDoc **)uvec_get(r->docs, i));
    }
    uvec_free(r->docs);
    utdb__free(r);
}

size_t uresult_count(const UResult *r)
{
    return r ? (size_t)uvec_size(r->docs) : 0;
}

UDoc *uresult_get(const UResult *r, size_t i)
{
    if (!r || (int)i >= uvec_size(r->docs)) return NULL;
    return *(UDoc **)uvec_get(r->docs, (int)i);
}

int uresult_error(const UResult *r)
{
    return r ? r->err : UTINYDB_ERR_NULL;
}

UVec *uresult_docs(UResult *r)
{
    return r ? r->docs : NULL;
}

int uresult_owned(const UResult *r)
{
    return r ? r->owned : 0;
}

/* ============================================================
 * Collection queries
 * ============================================================ */

UVec *ucol_find_where(const UCollection *col, const UQuery *q)
{
    UVec *results = uvec_new(sizeof(UDoc *));
    if (!col) return results;
    UCOL_LOCK(col);
    for (size_t i = 0; i < col->count; i++) {
        if (uq_matches(q, col->docs[i]))
            uvec_add(results, &col->docs[i]);
    }
    UCOL_UNLOCK(col);
    return results;
}

size_t ucol_count_where(const UCollection *col, const UQuery *q)
{
    if (!col) return 0;
    UCOL_LOCK(col);
    size_t n = 0;
    for (size_t i = 0; i < col->count; i++) {
        if (uq_matches(q, col->docs[i])) n++;
    }
    UCOL_UNLOCK(col);
    return n;
}

UResult *ucol_query(const UCollection *col, const UQuery *q,
                    const UQOpts *opts)
{
    if (!col)
        return ures__new(0, UTINYDB_ERR_NULL);
    UCOL_LOCK(col);

    UQOpts def;
    if (!opts) {
        uq_opts_default(&def);
        opts = &def;
    }

    /* 1. collect matches */
    UVec *matches = uvec_new(sizeof(UDoc *));
    for (size_t i = 0; i < col->count; i++) {
        if (uq_matches(q, col->docs[i]))
            uvec_add(matches, &col->docs[i]);
    }

    /* 2. sort (in place on the vector's pointer array) */
    if (opts->sort_field && uvec_size(matches) > 1) {
        int n = uvec_size(matches);
        UDoc **arr = (UDoc **)uvec_get(matches, 0);
        UDoc **tmp = (UDoc **)utdb__malloc(sizeof(UDoc *) * (size_t)n);
        uq__msort(arr, tmp, (size_t)n, opts->sort_field, opts->sort_desc);
        utdb__free(tmp);
    }

    /* 3. offset + limit */
    int n = uvec_size(matches);
    int start = 0;
    if (opts->offset > 0) start = opts->offset < n ? opts->offset : n;
    int end = n;
    if (opts->limit >= 0 && start + opts->limit < n)
        end = start + opts->limit;

    /* 4. build result (projection = owned clones) */
    int proj = opts->proj && opts->proj_count > 0;
    UResult *r = ures__new(proj, UTINYDB_OK);
    for (int i = start; i < end; i++) {
        UDoc *d = *(UDoc **)uvec_get(matches, i);
        if (proj) {
            UDoc *c = udoc_clone(d);
            /* keep only requested fields (+ _id when present) */
            size_t k = 0;
            while (k < udoc_field_count(c)) {
                const UField *f = udoc_field_at(c, k);
                int keep = strcmp(f->key, "_id") == 0;
                if (!keep) {
                    for (int j = 0; j < opts->proj_count && !keep; j++) {
                        if (opts->proj[j] &&
                            strcmp(f->key, opts->proj[j]) == 0)
                            keep = 1;
                    }
                }
                if (keep) {
                    k++;
                } else {
                    udoc_remove_field(c, f->key);
                }
            }
            uvec_add(r->docs, &c);
        } else {
            uvec_add(r->docs, &d);
        }
    }
    uvec_free(matches);
    UCOL_UNLOCK(col);
    return r;
}
