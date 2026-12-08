/*
 * utinydb_aggregate.c — upsert / distinct / group_by / aliases.
 *
 * Feature parity with the Python reference (see python/utinydb/
 * collection.py: upsert, distinct, group_by, search, truncate,
 * to_list, from_list).
 */

#include "utinydb.h"
#include "utinydb_internal.h"

#include <stdio.h>
#include <string.h>

/* ------------------------------------------------------------ *
 * Helpers
 * ------------------------------------------------------------ */

static const UVal *doc_field_val(const UDoc *doc, const char *key)
{
    for (size_t i = 0; i < udoc_field_count(doc); i++) {
        const UField *f = udoc_field_at(doc, i);
        if (strcmp(f->key, key) == 0) return &f->value;
    }
    return NULL;
}

/* Store *v under key (moves ownership of nested payloads, frees v). */
static void doc_set_uval(UDoc *doc, const char *key, UVal *v)
{
    switch (v->type) {
    case UTDB_NULL:   udoc_set_null(doc, key); break;
    case UTDB_BOOL:   udoc_set_bool(doc, key, v->bool_val); break;
    case UTDB_INT:    udoc_set_int(doc, key, v->int_val); break;
    case UTDB_DOUBLE: udoc_set_dbl(doc, key, v->dbl_val); break;
    case UTDB_STRING: udoc_set_str(doc, key, v->str_val); break;
    case UTDB_OBJECT:
        udoc_set_object(doc, key, v->obj_val);
        v->obj_val = NULL;
        break;
    case UTDB_ARRAY:
        udoc_set_array(doc, key, v->arr_val);
        v->arr_val = NULL;
        break;
    }
    uval_free(v);
}

/* Numeric view of a value: 1 when int/double (bool excluded). */
static int val_as_num(const UVal *v, double *out)
{
    if (v->type == UTDB_INT) {
        *out = (double)v->int_val;
        return 1;
    }
    if (v->type == UTDB_DOUBLE) {
        *out = v->dbl_val;
        return 1;
    }
    return 0;
}

/* ------------------------------------------------------------ *
 * upsert
 * ------------------------------------------------------------ */

UDoc *ucol_upsert(UCollection *col, const UDoc *query, const UDoc *data)
{
    if (!col || !query || !data) return NULL;
    UDoc *existing = ucol_find_one(col, query);
    if (existing) {
        int id = udoc_id(existing);
        /* update_by_id never applies an "_id" from data (documented) */
        ucol_update_by_id(col, id, data);
        return ucol_get(col, id);
    }
    return ucol_insert(col, data);
}

/* ------------------------------------------------------------ *
 * distinct
 * ------------------------------------------------------------ */

UVec *ucol_distinct(const UCollection *col, const char *field,
                    const UDoc *query)
{
    UVec *out = uvec_new(sizeof(UVal));
    if (!col || !field) return out;
    UCOL_LOCK(col);
    for (size_t i = 0; i < col->count; i++) {
        const UDoc *doc = col->docs[i];
        if (!udoc__matches(doc, query)) continue;
        const UVal *v = doc_field_val(doc, field);
        if (!v) continue;
        int dup = 0;
        for (int j = 0; j < uvec_size(out); j++) {
            if (uval_eq((const UVal *)uvec_get(out, j), v)) {
                dup = 1;
                break;
            }
        }
        if (!dup) {
            UVal c = uval_clone(v);
            uvec_add(out, &c);
        }
    }
    UCOL_UNLOCK(col);
    return out;
}

/* ------------------------------------------------------------ *
 * group_by
 * ------------------------------------------------------------ */

void utinydb_group_opts_default(UGroupOpts *opts)
{
    if (!opts) return;
    opts->with_count = 0;
    opts->avg_field = NULL;
    opts->sum_field = NULL;
    opts->min_field = NULL;
    opts->max_field = NULL;
}

typedef struct {
    UVal  key;
    UVec *members;      /* UDoc* borrowed from the collection */
} CsvGroup;

/* Numeric stats over the group members for one aggregate field. */
typedef struct {
    int    n;          /* numeric values seen          */
    int    all_int;    /* every one of them was an int */
    double sum;
    double min;
    double max;
} NumStats;

static NumStats group_stats(const UVec *members, const char *field)
{
    NumStats st = {0, 1, 0.0, 0.0, 0.0};
    for (int i = 0; i < uvec_size(members); i++) {
        const UDoc *d = *(UDoc *const *)uvec_get(members, i);
        const UVal *v = doc_field_val(d, field);
        double num;
        if (!v || !val_as_num(v, &num)) continue;
        if (v->type != UTDB_INT) st.all_int = 0;
        if (st.n == 0) {
            st.sum = st.min = st.max = num;
        } else {
            st.sum += num;
            if (num < st.min) st.min = num;
            if (num > st.max) st.max = num;
        }
        st.n++;
    }
    return st;
}

/* Write one aggregate under "<prefix>_<field>"; empty group -> null. */
static void set_aggregate(UDoc *row, const char *prefix, const char *field,
                          const NumStats *st, int kind /* 0 avg 1 sum 2 min 3 max */)
{
    char key[256];
    snprintf(key, sizeof key, "%s_%s", prefix, field);
    if (st->n == 0) {
        udoc_set_null(row, key);
        return;
    }
    if (kind == 0) {                        /* avg -> always double */
        udoc_set_dbl(row, key, st->sum / (double)st->n);
    } else {
        double v = kind == 1 ? st->sum : (kind == 2 ? st->min : st->max);
        if (st->all_int)
            udoc_set_int(row, key, (long long)v);
        else
            udoc_set_dbl(row, key, v);
    }
}

UVec *ucol_group_by(const UCollection *col, const char *field,
                    const UDoc *query, const UGroupOpts *opts)
{
    UVec *rows = uvec_new(sizeof(UDoc *));
    if (!col || !field) return rows;

    UCOL_LOCK(col);
    UVec *groups = uvec_new(sizeof(CsvGroup));
    for (size_t i = 0; i < col->count; i++) {
        const UDoc *doc = col->docs[i];
        if (!udoc__matches(doc, query)) continue;
        const UVal *v = doc_field_val(doc, field);
        UVal key = v ? uval_clone(v) : uval_null();
        int gi = -1;
        for (int j = 0; j < uvec_size(groups); j++) {
            CsvGroup *g = (CsvGroup *)uvec_get(groups, j);
            if (uval_eq(&g->key, &key)) {
                gi = j;
                break;
            }
        }
        if (gi < 0) {
            CsvGroup g;
            g.key = key;
            g.members = uvec_new(sizeof(UDoc *));
            uvec_add(groups, &g);
            gi = uvec_size(groups) - 1;
        } else {
            uval_free(&key);
        }
        CsvGroup *g = (CsvGroup *)uvec_get(groups, gi);
        UDoc *borrowed = (UDoc *)doc;
        uvec_add(g->members, &borrowed);
    }

    for (int j = 0; j < uvec_size(groups); j++) {
        CsvGroup *g = (CsvGroup *)uvec_get(groups, j);
        UDoc *row = udoc_new();
        UVal kcopy = uval_clone(&g->key);
        doc_set_uval(row, field, &kcopy);
        if (opts && opts->with_count)
            udoc_set_int(row, "count", (long long)uvec_size(g->members));
        if (opts && opts->avg_field) {
            NumStats st = group_stats(g->members, opts->avg_field);
            set_aggregate(row, "avg", opts->avg_field, &st, 0);
        }
        if (opts && opts->sum_field) {
            NumStats st = group_stats(g->members, opts->sum_field);
            set_aggregate(row, "sum", opts->sum_field, &st, 1);
        }
        if (opts && opts->min_field) {
            NumStats st = group_stats(g->members, opts->min_field);
            set_aggregate(row, "min", opts->min_field, &st, 2);
        }
        if (opts && opts->max_field) {
            NumStats st = group_stats(g->members, opts->max_field);
            set_aggregate(row, "max", opts->max_field, &st, 3);
        }
        uvec_add(rows, &row);
        uval_free(&g->key);
        uvec_free(g->members);
    }
    uvec_free(groups);
    UCOL_UNLOCK(col);
    return rows;
}

/* ------------------------------------------------------------ *
 * Aliases
 * ------------------------------------------------------------ */

UVec *ucol_search(const UCollection *col, const UDoc *query)
{
    return ucol_find(col, query);
}

int ucol_truncate(UCollection *col)
{
    return ucol_clear(col);
}

UVec *ucol_to_list(const UCollection *col)
{
    return ucol_find_clone(col, NULL);
}

int ucol_from_list(UCollection *col, const UDoc **docs, size_t count)
{
    return ucol_insert_many(col, docs, count);
}
