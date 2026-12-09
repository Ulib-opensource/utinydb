/*
 * utinydb_ops.c — atomic update operations (ops).
 *
 * Feature parity with the Python reference (python/utinydb/operations.py
 * + Collection._apply_update): build the change on a copy, then commit
 * in place; "_id" is immutable and checked BEFORE anything is applied.
 *
 * Field names are top-level only for now (dot paths land with the
 * nested-path feature).
 */

#include "utinydb.h"
#include "utinydb_internal.h"

#include <string.h>
#include <time.h>

/* ------------------------------------------------------------ *
 * Helpers
 * ------------------------------------------------------------ */

static const UVal *doc_get(const UDoc *doc, const char *key)
{
    for (size_t i = 0; i < doc->count; i++)
        if (strcmp(doc->fields[i].key, key) == 0)
            return &doc->fields[i].value;
    return NULL;
}

/* Store *v under key (moves nested ownership, always frees v). */
static void doc_put(UDoc *doc, const char *key, UVal *v)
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

static void doc_put_clone(UDoc *doc, const char *key, const UVal *src)
{
    UVal c = uval_clone(src);
    doc_put(doc, key, &c);
}

static int val_is_num(const UVal *v, double *out, int *is_int,
                      long long *iout)
{
    if (v->type == UTDB_INT) {
        *out = (double)v->int_val;
        *is_int = 1;
        *iout = v->int_val;
        return 1;
    }
    if (v->type == UTDB_DOUBLE) {
        *out = v->dbl_val;
        *is_int = 0;
        *iout = 0;
        return 1;
    }
    return 0;
}

/* ------------------------------------------------------------ *
 * Constructors
 * ------------------------------------------------------------ */

static UOp op_new(UOpType type, const char *field)
{
    UOp op;
    op.type = type;
    op.field = field;
    op.field2 = NULL;
    op.value = uval_null();
    op.amount = 0;
    return op;
}

UOp utinydb_op_increment(const char *field, double amount)
{
    UOp op = op_new(UTDB_OP_INCREMENT, field);
    op.amount = amount;
    return op;
}

UOp utinydb_op_decrement(const char *field, double amount)
{
    UOp op = op_new(UTDB_OP_DECREMENT, field);
    op.amount = amount;
    return op;
}

UOp utinydb_op_set(const char *field, UVal value)
{
    UOp op = op_new(UTDB_OP_SET, field);
    op.value = value;               /* borrowed for the call */
    return op;
}

UOp utinydb_op_unset(const char *field)
{
    return op_new(UTDB_OP_UNSET, field);
}

UOp utinydb_op_push(const char *field, UVal value)
{
    UOp op = op_new(UTDB_OP_PUSH, field);
    op.value = value;
    return op;
}

UOp utinydb_op_pull(const char *field, UVal value)
{
    UOp op = op_new(UTDB_OP_PULL, field);
    op.value = value;
    return op;
}

UOp utinydb_op_add_to_set(const char *field, UVal value)
{
    UOp op = op_new(UTDB_OP_ADD_TO_SET, field);
    op.value = value;
    return op;
}

UOp utinydb_op_min(const char *field, UVal value)
{
    UOp op = op_new(UTDB_OP_MIN, field);
    op.value = value;
    return op;
}

UOp utinydb_op_max(const char *field, UVal value)
{
    UOp op = op_new(UTDB_OP_MAX, field);
    op.value = value;
    return op;
}

UOp utinydb_op_toggle(const char *field)
{
    return op_new(UTDB_OP_TOGGLE, field);
}

UOp utinydb_op_current_timestamp(const char *field)
{
    return op_new(UTDB_OP_CURRENT_TIMESTAMP, field);
}

UOp utinydb_op_remove_field(const char *field)
{
    return op_new(UTDB_OP_REMOVE_FIELD, field);
}

UOp utinydb_op_rename_field(const char *old_name, const char *new_name)
{
    UOp op = op_new(UTDB_OP_RENAME_FIELD, old_name);
    op.field2 = new_name;
    return op;
}

void utinydb_op_free(UOp *op)
{
    if (!op) return;
    uval_free(&op->value);
    op->value = uval_null();
}

/* ------------------------------------------------------------ *
 * Apply one op to a candidate document
 * ------------------------------------------------------------ */

static void apply_numeric(UDoc *doc, const UOp *op, int subtract)
{
    const UVal *cur = doc_get(doc, op->field);
    double num = 0;
    int is_int = 1;
    long long inum = 0;
    if (cur && cur->type != UTDB_NULL &&
        !val_is_num(cur, &num, &is_int, &inum)) {
        is_int = 1;                 /* non-numeric behaves like 0 */
        inum = 0;
        num = 0;
    } else if (cur && cur->type == UTDB_NULL) {
        /* keep 0 */
    }
    double result = (is_int ? (double)inum : num) +
                    (subtract ? -op->amount : op->amount);
    if (is_int && op->amount == (double)(long long)op->amount) {
        long long ires = inum + (subtract ? -(long long)op->amount
                                          : (long long)op->amount);
        udoc_set_int(doc, op->field, ires);
    } else {
        udoc_set_dbl(doc, op->field, result);
    }
}

static void apply_minmax(UDoc *doc, const UOp *op, int is_max)
{
    const UVal *cur = doc_get(doc, op->field);
    if (!cur || cur->type == UTDB_NULL) {
        doc_put_clone(doc, op->field, &op->value);
        return;
    }
    int replace = 0;
    if ((cur->type == UTDB_INT || cur->type == UTDB_DOUBLE) &&
        (op->value.type == UTDB_INT || op->value.type == UTDB_DOUBLE)) {
        double a, b;
        int ia, ib;
        long long la, lb;
        val_is_num(&op->value, &a, &ia, &la);
        val_is_num(cur, &b, &ib, &lb);
        replace = is_max ? (a > b) : (a < b);
    } else if (cur->type == UTDB_STRING && op->value.type == UTDB_STRING) {
        int cmp = strcmp(op->value.str_val, cur->str_val);
        replace = is_max ? (cmp > 0) : (cmp < 0);
    } else {
        return;                     /* mixed types: python TypeError -> skip */
    }
    if (replace) doc_put_clone(doc, op->field, &op->value);
}

static void apply_toggle(UDoc *doc, const UOp *op)
{
    const UVal *cur = doc_get(doc, op->field);
    int truthy;
    if (!cur || cur->type == UTDB_NULL) {
        truthy = 0;                 /* missing -> set true */
    } else if (cur->type == UTDB_BOOL) {
        truthy = cur->bool_val;
    } else if (cur->type == UTDB_INT) {
        truthy = cur->int_val != 0;
    } else if (cur->type == UTDB_DOUBLE) {
        truthy = cur->dbl_val != 0;
    } else if (cur->type == UTDB_STRING) {
        truthy = cur->str_val[0] != '\0';
    } else {
        truthy = 1;                 /* objects/arrays are truthy */
    }
    udoc_set_bool(doc, op->field, !truthy);
}

static void apply_push(UDoc *doc, const UOp *op, int only_if_absent)
{
    const UVal *cur = doc_get(doc, op->field);
    UVec *arr;
    int created = 0;
    if (cur && cur->type == UTDB_ARRAY) {
        arr = cur->arr_val;
    } else if (!cur || cur->type == UTDB_NULL) {
        arr = uvec_new(sizeof(UVal));       /* python: create the list */
        created = 1;
    } else {
        return;                             /* not a list -> no-op */
    }
    if (only_if_absent) {
        for (int i = 0; i < uvec_size(arr); i++) {
            if (uval_eq((const UVal *)uvec_get(arr, i), &op->value)) {
                if (created) uvec_free(arr);
                return;
            }
        }
    }
    {
        UVal c = uval_clone(&op->value);
        uvec_add(arr, &c);
    }
    if (created) udoc_set_array(doc, op->field, arr);   /* takes ownership */
}

static void apply_pull(UDoc *doc, const UOp *op)
{
    const UVal *cur = doc_get(doc, op->field);
    if (!cur || cur->type != UTDB_ARRAY) return;
    UVec *arr = cur->arr_val;
    int i = 0;
    while (i < uvec_size(arr)) {
        if (uval_eq((const UVal *)uvec_get(arr, i), &op->value)) {
            uval_free((UVal *)uvec_get(arr, i));
            uvec_remove(arr, i);    /* keeps order */
        } else {
            i++;
        }
    }
}

static void apply_one(UDoc *doc, const UOp *op)
{
    switch (op->type) {
    case UTDB_OP_INCREMENT: apply_numeric(doc, op, 0); break;
    case UTDB_OP_DECREMENT: apply_numeric(doc, op, 1); break;
    case UTDB_OP_SET:       doc_put_clone(doc, op->field, &op->value); break;
    case UTDB_OP_UNSET:
    case UTDB_OP_REMOVE_FIELD:
        udoc_remove_field(doc, op->field);
        break;
    case UTDB_OP_PUSH:      apply_push(doc, op, 0); break;
    case UTDB_OP_ADD_TO_SET: apply_push(doc, op, 1); break;
    case UTDB_OP_PULL:      apply_pull(doc, op); break;
    case UTDB_OP_MIN:       apply_minmax(doc, op, 0); break;
    case UTDB_OP_MAX:       apply_minmax(doc, op, 1); break;
    case UTDB_OP_TOGGLE:    apply_toggle(doc, op); break;
    case UTDB_OP_CURRENT_TIMESTAMP: {
        time_t now = time(NULL);
        struct tm tmv;
        localtime_r(&now, &tmv);
        char buf[32];
        strftime(buf, sizeof buf, "%Y-%m-%dT%H:%M:%S", &tmv);
        udoc_set_str(doc, op->field, buf);
        break;
    }
    case UTDB_OP_RENAME_FIELD: {
        if (!op->field || !op->field2) break;
        const UVal *v = doc_get(doc, op->field);
        if (!v) break;              /* missing old name: no-op */
        UVal c = uval_clone(v);
        udoc_remove_field(doc, op->field);
        doc_put(doc, op->field2, &c);   /* overwrites like python */
        break;
    }
    }
}

/* ------------------------------------------------------------ *
 * Validation & commit
 * ------------------------------------------------------------ */

static int ops_validate(const UOp *ops, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        const char *f = ops[i].field;
        if (f && strcmp(f, "_id") == 0) return 0;
    }
    return 1;
}

/* Commit candidate onto doc in place (identity preserved). */
static void doc_commit(UDoc *doc, const UDoc *cand)
{
    int keep = doc->_id;
    udoc_clear(doc);
    doc->_id = keep;
    for (size_t i = 0; i < cand->count; i++) {
        const UField *f = &cand->fields[i];
        doc_put_clone(doc, f->key, &f->value);
    }
}

static int apply_ops_to(UCollection *col, UDoc *doc,
                        const UOp *ops, size_t count)
{
    (void)col;
    UDoc *cand = udoc_clone(doc);
    for (size_t i = 0; i < count; i++)
        apply_one(cand, &ops[i]);
    doc_commit(doc, cand);
    udoc_free(cand);
    return 1;
}

/* ------------------------------------------------------------ *
 * Public API
 * ------------------------------------------------------------ */

int ucol_update_by_id_ops(UCollection *col, int id,
                          const UOp *ops, size_t count)
{
    if (!col || !ops) {
        if (col && col->db) col->db->last_error = UTINYDB_ERR_NULL;
        return -1;
    }
    if (!ops_validate(ops, count)) {
        if (col->db) col->db->last_error = UTINYDB_ERR_CONSTRAINT;
        return -1;
    }
    UCOL_LOCK(col);
    UDoc *doc = ucol_get(col, id);
    if (!doc) {
        UCOL_UNLOCK(col);
        return 0;
    }
    /* python _apply_update: before_update(ops) then apply then
     * after_update(doc) — a non-zero hook return aborts */
    if (utdb__run_ops_hook(col, UTINYDB_HOOK_BEFORE_UPDATE,
                           ops, count) != 0) {
        col->db->last_error = UTINYDB_ERR_HOOK;
        UCOL_UNLOCK(col);
        return -1;
    }
    /* schema: validate the prospective doc BEFORE committing
     * (python candidate validation — no half-applied update) */
    if (col->schema) {
        UDoc *cand = udoc_clone(doc);
        int ok_c = apply_ops_to(col, cand, ops, count);
        int rc = ok_c ? utdb__schema_validate(col, cand, 0)
                      : UTINYDB_ERR_CONSTRAINT;
        udoc_free(cand);
        if (rc != 0) {
            if (!ok_c) col->db->last_error = UTINYDB_ERR_CONSTRAINT;
            UCOL_UNLOCK(col);
            return -1;
        }
    }
    int ok = apply_ops_to(col, doc, ops, count);
    if (ok) {
        if (utdb__indexes_rebuild(col) != 0) {
            UCOL_UNLOCK(col);
            return -1;   /* doc stays committed (python) */
        }
        utdb__cache_invalidate(col->db, col->name);
    }
    if (ok) utdb__auto_save(col->db);
    if (utdb__run_after_doc(col, UTINYDB_HOOK_AFTER_UPDATE, doc) != 0) {
        col->db->last_error = UTINYDB_ERR_HOOK;
        UCOL_UNLOCK(col);
        return -1;
    }
    UCOL_UNLOCK(col);
    return ok;
}

int ucol_update_ops(UCollection *col, const UDoc *query,
                    const UOp *ops, size_t count)
{
    if (!col || !query || !ops) {
        if (col && col->db) col->db->last_error = UTINYDB_ERR_NULL;
        return -1;
    }
    if (!ops_validate(ops, count)) {
        if (col->db) col->db->last_error = UTINYDB_ERR_CONSTRAINT;
        return -1;
    }
    UCOL_LOCK(col);
    int updated = 0;
    for (size_t i = 0; i < col->count; i++) {
        if (udoc__matches(col->docs[i], query)) {
            if (utdb__run_ops_hook(col, UTINYDB_HOOK_BEFORE_UPDATE,
                                   ops, count) != 0) {
                if (updated > 0) utdb__auto_save(col->db);
                col->db->last_error = UTINYDB_ERR_HOOK;
                UCOL_UNLOCK(col);
                return -1;   /* earlier docs stay committed (python) */
            }
            if (col->schema) {
                UDoc *cand = udoc_clone(col->docs[i]);
                int ok_c = apply_ops_to(col, cand, ops, count);
                int rc = ok_c
                    ? utdb__schema_validate(col, cand, 0)
                    : UTINYDB_ERR_CONSTRAINT;
                udoc_free(cand);
                if (rc != 0) {
                    if (!ok_c)
                        col->db->last_error = UTINYDB_ERR_CONSTRAINT;
                    if (updated > 0) utdb__auto_save(col->db);
                    UCOL_UNLOCK(col);
                    return -1;   /* earlier docs stay committed */
                }
            }
            apply_ops_to(col, col->docs[i], ops, count);
            if (utdb__indexes_rebuild(col) != 0) {
                if (updated > 0) utdb__auto_save(col->db);
                UCOL_UNLOCK(col);
                return -1;   /* earlier docs stay committed */
            }
            updated++;
            utdb__cache_invalidate(col->db, col->name);
            if (utdb__run_after_doc(col, UTINYDB_HOOK_AFTER_UPDATE,
                                    col->docs[i]) != 0) {
                if (updated > 0) utdb__auto_save(col->db);
                col->db->last_error = UTINYDB_ERR_HOOK;
                UCOL_UNLOCK(col);
                return -1;
            }
        }
    }
    if (updated > 0) utdb__auto_save(col->db);
    UCOL_UNLOCK(col);
    return updated;
}
