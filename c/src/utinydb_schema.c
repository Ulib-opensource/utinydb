/* Schema validation + light foreign keys — python schema.py parity.
 *
 * Session-level: schemas are NOT persisted in the file format.
 * Spec is JSON so C callers can declare rules without lambdas:
 *
 *   ucol_schema_json(col,
 *       "{\"age\": \"int\","
 *       " \"name\": {\"type\": \"str\", \"required\": true},"
 *       " \"plan\": {\"type\": \"str\", \"default\": \"free\"},"
 *       " \"role\": {\"in\": [\"admin\", \"user\"]},"
 *       " \"score\": {\"type\": [\"int\", \"float\"]}}");
 *
 * `check` callables attach separately (ucol_schema_check).
 * Type names: null bool int double|float string|str object array
 * (or an array of names for a union). bool is NOT accepted for int
 * fields; int IS accepted for double fields (python strictness).
 *
 * Errors: ConstraintError -> UTINYDB_ERR_CONSTRAINT; bad spec /
 * bad default (python QueryError) -> UTINYDB_ERR_INVALID.
 */
#include "utinydb.h"
#include "utinydb_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char     *field;
    unsigned  type_mask;       /* 1u << UValType; 0 = any type */
    char     *type_desc;       /* "int", "int/float" — error text */
    int       required;
    int       has_default;
    UVal      default_v;       /* owned when has_default        */
    UVec     *allowed;         /* owned UVal list, NULL = none  */
    int     (**checks)(void *user, const UVal *value);
    void     **check_users;
    size_t     n_checks, cap_checks;
} UtFieldRule;

typedef struct {
    char *field;
    char *ref_col;
    char *ref_field;           /* "_id" when NULL was passed    */
} UtFK;

typedef struct {
    UtFieldRule *rules;
    size_t       n_rules, cap_rules;
    UtFK        *fks;
    size_t       n_fks, cap_fks;
} UtSchema;

/* ---------------------------------------------------------------- */
/* helpers                                                          */
/* ---------------------------------------------------------------- */

static int type_bit(const char *s, unsigned *out)
{
    if (!strcmp(s, "null"))   { *out = 1u << UTDB_NULL;   return 0; }
    if (!strcmp(s, "bool"))   { *out = 1u << UTDB_BOOL;   return 0; }
    if (!strcmp(s, "int"))    { *out = 1u << UTDB_INT;    return 0; }
    if (!strcmp(s, "double") || !strcmp(s, "float")) {
        /* python: int is accepted for float fields            */
        *out = (1u << UTDB_DOUBLE) | (1u << UTDB_INT);
        return 0;
    }
    if (!strcmp(s, "string") || !strcmp(s, "str")) {
        *out = 1u << UTDB_STRING; return 0;
    }
    if (!strcmp(s, "object")) { *out = 1u << UTDB_OBJECT; return 0; }
    if (!strcmp(s, "array"))  { *out = 1u << UTDB_ARRAY;  return 0; }
    return -1;
}

static const char *type_names[] = {
    "null", "bool", "int", "double", "string", "object", "array"
};

/* "int" / "int/float" — python _type_name joins with '/' */
static char *type_desc_build(unsigned mask)
{
    if (mask == 0) return utdb__strdup("any");
    char buf[128];
    size_t off = 0;
    for (unsigned b = 0; b < 7; b++) {
        if (mask & (1u << b)) {
            int n = snprintf(buf + off, sizeof(buf) - off, "%s%s",
                             off ? "/" : "", type_names[b]);
            if (n < 0 || (size_t)n >= sizeof(buf) - off) break;
            off += (size_t)n;
        }
    }
    return utdb__strdup(buf);
}

static int type_ok(unsigned mask, UValType t)
{
    if (mask == 0) return 1;
    return (mask & (1u << (unsigned)t)) != 0;
}

static UtSchema *schema_of(const UCollection *col)
{
    return col ? (UtSchema *)col->schema : NULL;
}

static UtFieldRule *find_rule(UtSchema *s, const char *field)
{
    for (size_t i = 0; i < s->n_rules; i++)
        if (!strcmp(s->rules[i].field, field)) return &s->rules[i];
    return NULL;
}

static void rule_clear(UtFieldRule *r)
{
    utdb__free(r->field);
    utdb__free(r->type_desc);
    if (r->has_default) uval_free(&r->default_v);
    if (r->allowed) {
        for (size_t i = 0; i < uvec_count(r->allowed); i++)
            uval_free((UVal *)uvec_get(r->allowed, (int)i));
        uvec_free(r->allowed);
    }
    utdb__free(r->checks);
    utdb__free(r->check_users);
    memset(r, 0, sizeof(*r));
}

void utdb__schema_free(UCollection *col)
{
    UtSchema *s = schema_of(col);
    if (!s) return;
    for (size_t i = 0; i < s->n_rules; i++) rule_clear(&s->rules[i]);
    utdb__free(s->rules);
    for (size_t i = 0; i < s->n_fks; i++) {
        utdb__free(s->fks[i].field);
        utdb__free(s->fks[i].ref_col);
        utdb__free(s->fks[i].ref_field);
    }
    utdb__free(s->fks);
    utdb__free(s);
    col->schema = NULL;
}

static UtSchema *schema_ensure(UCollection *col)
{
    if (!col->schema) {
        UtSchema *s = (UtSchema *)utdb__malloc(sizeof(UtSchema));
        memset(s, 0, sizeof(*s));
        col->schema = s;
    }
    return (UtSchema *)col->schema;
}

static void set_err(UCollection *col, int code)
{
    if (col && col->db) col->db->last_error = code;
}

/* ---------------------------------------------------------------- */
/* declaration                                                      */
/* ---------------------------------------------------------------- */

/* spec value: "int" | {"type": ..., "required": .., "default": ..,
 *                       "in": [...] }  — python FieldRule(spec)     */
static int declare_field(UCollection *col, const char *field,
                         const UVal *spec)
{
    UtSchema *s = schema_ensure(col);
    unsigned mask = 0;
    char *desc = NULL;
    int required = 0;
    int has_default = 0;
    UVal defv;
    memset(&defv, 0, sizeof(defv));
    UVec *allowed = NULL;

    if (spec->type == UTDB_STRING) {
        if (type_bit(spec->str_val, &mask) != 0) return -1;
        desc = utdb__strdup(spec->str_val);
    } else if (spec->type == UTDB_OBJECT) {
        UDoc *obj = spec->obj_val;
        for (size_t i = 0; i < udoc_field_count(obj); i++) {
            const UField *kf = udoc_field_at(obj, i);
            if (!strcmp(kf->key, "type")) {
                if (kf->value.type == UTDB_STRING) {
                    if (type_bit(kf->value.str_val, &mask) != 0)
                        return -1;
                } else if (kf->value.type == UTDB_ARRAY) {
                    mask = 0;
                    for (size_t j = 0; j < uvec_count(kf->value.arr_val);
                         j++) {
                        const UVal *tn =
                            (const UVal *)uvec_get(kf->value.arr_val, (int)j);
                        unsigned b;
                        if (tn->type != UTDB_STRING ||
                            type_bit(tn->str_val, &b) != 0) return -1;
                        mask |= b;
                    }
                } else {
                    return -1;
                }
            } else if (!strcmp(kf->key, "required")) {
                if (kf->value.type != UTDB_BOOL) return -1;
                required = kf->value.bool_val;
            } else if (!strcmp(kf->key, "default")) {
                defv = uval_clone(&kf->value);
                has_default = 1;
            } else if (!strcmp(kf->key, "in")) {
                if (kf->value.type != UTDB_ARRAY) return -1;
                allowed = uvec_new(sizeof(UVal));
                for (size_t j = 0; j < uvec_count(kf->value.arr_val);
                     j++) {
                    UVal c = uval_clone(
                        (const UVal *)uvec_get(kf->value.arr_val, (int)j));
                    uvec_add(allowed, &c);
                }
            } else {
                /* unknown key — python FieldRule ignores extras? it
                 * reads known keys only; be strict like a typo
                 * guard: reject. */
                if (allowed) uvec_free(allowed);
                if (has_default) uval_free(&defv);
                utdb__free(desc);
                return -1;
            }
        }
        desc = type_desc_build(mask);
    } else {
        return -1;
    }

    /* python: default validated against the type at declaration
     * (QueryError) — here UTINYDB_ERR_INVALID                  */
    if (has_default && !type_ok(mask, defv.type)) {
        if (allowed) uvec_free(allowed);
        uval_free(&defv);
        utdb__free(desc);
        return -2;
    }

    UtFieldRule *r = find_rule(s, field);
    if (r) {
        rule_clear(r);          /* re-declaring replaces (python) */
    } else {
        if (s->n_rules == s->cap_rules) {
            s->cap_rules = s->cap_rules ? s->cap_rules * 2 : 4;
            s->rules = (UtFieldRule *)utdb__realloc(
                s->rules, sizeof(UtFieldRule) * s->cap_rules);
        }
        r = &s->rules[s->n_rules++];
        memset(r, 0, sizeof(*r));
    }
    r->field = utdb__strdup(field);
    r->type_mask = mask;
    r->type_desc = desc;
    r->required = required;
    r->has_default = has_default;
    r->default_v = defv;
    r->allowed = allowed;
    return 0;
}

int ucol_schema_json(UCollection *col, const char *spec_json)
{
    if (!col || !spec_json) {
        set_err(col, UTINYDB_ERR_NULL);
        return -1;
    }
    UDoc *spec = utinydb__json_parse_doc(spec_json);
    if (!spec) {
        set_err(col, UTINYDB_ERR_JSON);
        return -1;
    }
    int rc = 0;
    for (size_t i = 0; i < udoc_field_count(spec); i++) {
        const UField *f = udoc_field_at(spec, i);
        rc = declare_field(col, f->key, &f->value);
        if (rc != 0) break;
    }
    udoc_free(spec);
    if (rc != 0) {
        set_err(col, UTINYDB_ERR_INVALID);
        return -1;
    }
    return 0;
}

int ucol_schema_check(UCollection *col, const char *field,
                      int (*fn)(void *user, const UVal *value),
                      void *user)
{
    if (!col || !field || !fn) {
        set_err(col, UTINYDB_ERR_NULL);
        return -1;
    }
    UtSchema *s = schema_ensure(col);
    UtFieldRule *r = find_rule(s, field);
    if (!r) {
        /* bare rule: check-only field (no type constraint) */
        if (s->n_rules == s->cap_rules) {
            s->cap_rules = s->cap_rules ? s->cap_rules * 2 : 4;
            s->rules = (UtFieldRule *)utdb__realloc(
                s->rules, sizeof(UtFieldRule) * s->cap_rules);
        }
        r = &s->rules[s->n_rules++];
        memset(r, 0, sizeof(*r));
        r->field = utdb__strdup(field);
        r->type_desc = utdb__strdup("any");
    }
    if (r->n_checks == r->cap_checks) {
        r->cap_checks = r->cap_checks ? r->cap_checks * 2 : 4;
        r->checks = (int (**)(void *, const UVal *))utdb__realloc(
            r->checks, sizeof(void *) * r->cap_checks);
        r->check_users = (void **)utdb__realloc(
            r->check_users, sizeof(void *) * r->cap_checks);
    }
    r->checks[r->n_checks] = fn;
    r->check_users[r->n_checks] = user;
    r->n_checks++;
    return 0;
}

int ucol_foreign_key(UCollection *col, const char *field,
                     const char *ref_collection, const char *ref_field)
{
    if (!col || !field || !ref_collection) {
        set_err(col, UTINYDB_ERR_NULL);
        return -1;
    }
    UtSchema *s = schema_ensure(col);
    if (s->n_fks == s->cap_fks) {
        s->cap_fks = s->cap_fks ? s->cap_fks * 2 : 4;
        s->fks = (UtFK *)utdb__realloc(s->fks,
                                       sizeof(UtFK) * s->cap_fks);
    }
    UtFK *fk = &s->fks[s->n_fks++];
    fk->field = utdb__strdup(field);
    fk->ref_col = utdb__strdup(ref_collection);
    fk->ref_field = utdb__strdup(ref_field ? ref_field : "_id");
    return 0;
}

size_t ucol_schema_fields(const UCollection *col, const char **out,
                          size_t cap)
{
    UtSchema *s = schema_of(col);
    if (!s) return 0;
    for (size_t i = 0; i < s->n_rules && i < cap; i++)
        out[i] = s->rules[i].field;
    return s->n_rules;
}

/* ---------------------------------------------------------------- */
/* validation (python Schema.validate_insert / validate_update)     */
/* ---------------------------------------------------------------- */

static void apply_default(UDoc *doc, const char *field, const UVal *d)
{
    switch (d->type) {
    case UTDB_NULL:   udoc_set_null(doc, field); break;
    case UTDB_BOOL:   udoc_set_bool(doc, field, d->bool_val); break;
    case UTDB_INT:    udoc_set_int(doc, field, d->int_val); break;
    case UTDB_DOUBLE: udoc_set_dbl(doc, field, d->dbl_val); break;
    case UTDB_STRING: udoc_set_str(doc, field, d->str_val); break;
    case UTDB_OBJECT:
        udoc_set_object(doc, field, udoc_clone(d->obj_val));
        break;
    case UTDB_ARRAY: {
        UVec *copy = uvec_new(sizeof(UVal));
        for (size_t i = 0; i < uvec_count(d->arr_val); i++) {
            UVal c = uval_clone((const UVal *)uvec_get(d->arr_val, (int)i));
            uvec_add(copy, &c);
        }
        udoc_set_array(doc, field, copy);
        break;
    }
    }
}

/* Returns 0 or UTINYDB_ERR_CONSTRAINT (sets col->db->last_error).
 * inserting=1 → defaults applied + required on missing;
 * inserting=0 → update rules (no defaults, absent field ok).      */
int utdb__schema_validate(const UCollection *col, UDoc *doc,
                          int inserting)
{
    UtSchema *s = schema_of(col);
    if (!s) return 0;

    for (size_t ri = 0; ri < s->n_rules; ri++) {
        const UtFieldRule *r = &s->rules[ri];
        const UField *f = NULL;
        for (size_t i = 0; i < doc->count; i++)
            if (!strcmp(doc->fields[i].key, r->field)) {
                f = &doc->fields[i];
                break;
            }
        int absent = (f == NULL);
        int is_null = (!absent && f->value.type == UTDB_NULL);

        if (absent || is_null) {
            if (inserting) {
                /* python: absent OR None both get the default   */
                if (r->has_default) {
                    apply_default(doc, r->field, &r->default_v);
                    /* fall through to re-validate the applied value */
                    f = NULL;
                    for (size_t i = 0; i < doc->count; i++)
                        if (!strcmp(doc->fields[i].key, r->field)) {
                            f = &doc->fields[i];
                            break;
                        }
                } else if (r->required) {
                    set_err((UCollection *)col,
                            UTINYDB_ERR_CONSTRAINT);
                    return UTINYDB_ERR_CONSTRAINT;
                } else {
                    continue;
                }
            } else {
                /* update: absent → skip; None + !required → skip;
                 * None + required → error                     */
                if (absent || !r->required) continue;
                set_err((UCollection *)col, UTINYDB_ERR_CONSTRAINT);
                return UTINYDB_ERR_CONSTRAINT;
            }
        }

        const UVal *v = &f->value;
        if (v->type == UTDB_NULL) {
            if (r->required) {
                set_err((UCollection *)col, UTINYDB_ERR_CONSTRAINT);
                return UTINYDB_ERR_CONSTRAINT;
            }
            continue;
        }
        if (!type_ok(r->type_mask, v->type)) {
            set_err((UCollection *)col, UTINYDB_ERR_CONSTRAINT);
            return UTINYDB_ERR_CONSTRAINT;
        }
        if (r->allowed) {
            int in = 0;
            for (size_t i = 0; i < uvec_count(r->allowed); i++)
                if (uval_eq(v, (const UVal *)uvec_get(
                                  r->allowed, (int)i))) {
                    in = 1;
                    break;
                }
            if (!in) {
                set_err((UCollection *)col, UTINYDB_ERR_CONSTRAINT);
                return UTINYDB_ERR_CONSTRAINT;
            }
        }
        for (size_t ci = 0; ci < r->n_checks; ci++) {
            if (!r->checks[ci](r->check_users[ci], v)) {
                set_err((UCollection *)col, UTINYDB_ERR_CONSTRAINT);
                return UTINYDB_ERR_CONSTRAINT;
            }
        }
    }

    /* light foreign keys: validated on insert/update only         */
    for (size_t ki = 0; ki < s->n_fks; ki++) {
        const UtFK *fk = &s->fks[ki];
        const UField *f = NULL;
        for (size_t i = 0; i < doc->count; i++)
            if (!strcmp(doc->fields[i].key, fk->field)) {
                f = &doc->fields[i];
                break;
            }
        if (!f || f->value.type == UTDB_NULL) continue;  /* no check */

        UTinyDB *db = (UTinyDB *)col->db;
        UCollection *ref = db
            ? utinydb_get_collection(db, fk->ref_col) : NULL;
        int found = 0;
        if (ref) {
            for (size_t i = 0; i < ref->count && !found; i++) {
                const UField *rf = NULL;
                for (size_t j = 0; j < ref->docs[i]->count; j++)
                    if (!strcmp(ref->docs[i]->fields[j].key,
                                fk->ref_field)) {
                        rf = &ref->docs[i]->fields[j];
                        break;
                    }
                if (rf && uval_eq(&rf->value, &f->value)) found = 1;
            }
        }
        if (!found) {
            set_err((UCollection *)col, UTINYDB_ERR_CONSTRAINT);
            return UTINYDB_ERR_CONSTRAINT;
        }
    }
    return 0;
}
