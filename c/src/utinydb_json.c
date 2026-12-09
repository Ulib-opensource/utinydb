/*
 * utinydb_json.c — Strict JSON parser/writer for UTinyDB
 *
 * Format:
 * {
 *   "_meta": { "version": 1, ... },
 *   "collection_name": [
 *     {"_id": 1, "key": "value", "nested": {...}, "tags": [...]},
 *     ...
 *   ],
 *   ...
 * }
 *
 * Guarantees (see README):
 *  - full validation: no partial documents, no trailing garbage
 *  - depth limit UTINYDB_MAX_JSON_DEPTH
 *  - strict numbers (no leading zeros, no overflow)
 *  - all escapes incl. \uXXXX (BMP + surrogate pairs -> UTF-8)
 *  - "_id" policy: repaired if missing, rejected if duplicated/non-positive
 */

#include "utinydb_internal.h"

#include <math.h>
#include <errno.h>

/* ============================================================
 * JSON Parser
 * ============================================================ */

typedef struct {
    const char *src;
    int         pos;
    int         len;
    int         depth;
} JParser;

static void jp_skip_ws(JParser *p)
{
    while (p->pos < p->len) {
        char c = p->src[p->pos];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r')
            p->pos++;
        else
            break;
    }
}

static char jp_peek(JParser *p)
{
    jp_skip_ws(p);
    if (p->pos >= p->len) return '\0';
    return p->src[p->pos];
}

static int jp_expect(JParser *p, char c)
{
    jp_skip_ws(p);
    if (p->pos >= p->len || p->src[p->pos] != c) return 0;
    p->pos++;
    return 1;
}

static int jp_enter(JParser *p)
{
    if (p->depth >= UTINYDB_MAX_JSON_DEPTH) return 0;
    p->depth++;
    return 1;
}

static void jp_leave(JParser *p)
{
    if (p->depth > 0) p->depth--;
}

static int jp_hex4(JParser *p, unsigned *out)
{
    if (p->pos + 4 > p->len) return 0;
    unsigned v = 0;
    for (int i = 0; i < 4; i++) {
        char c = p->src[p->pos + i];
        v <<= 4;
        if (c >= '0' && c <= '9') v |= (unsigned)(c - '0');
        else if (c >= 'a' && c <= 'f') v |= (unsigned)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v |= (unsigned)(c - 'A' + 10);
        else return 0;
    }
    p->pos += 4;
    *out = v;
    return 1;
}

/* Encode a Unicode code point as UTF-8 into buf (max 4 bytes). */
static int jp_utf8_append(char *buf, unsigned cp)
{
    if (cp <= 0x7F) {
        buf[0] = (char)cp;
        return 1;
    }
    if (cp <= 0x7FF) {
        buf[0] = (char)(0xC0 | (cp >> 6));
        buf[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp >= 0xD800 && cp <= 0xDFFF) return 0;   /* lone surrogate */
    if (cp <= 0xFFFF) {
        buf[0] = (char)(0xE0 | (cp >> 12));
        buf[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        buf[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    if (cp <= 0x10FFFF) {
        buf[0] = (char)(0xF0 | (cp >> 18));
        buf[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        buf[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        buf[3] = (char)(0x80 | (cp & 0x3F));
        return 4;
    }
    return 0;
}

/* Parse a JSON string. Returns 1 + malloc'd string (utdb__ allocator), 0 on
 * any error: unterminated string, invalid escape, raw control char,
 * invalid/lone surrogate. Never reads past p->len. */
static int jp_parse_string(JParser *p, char **out)
{
    jp_skip_ws(p);
    if (p->pos >= p->len || p->src[p->pos] != '"') return 0;
    p->pos++; /* opening quote */

    size_t cap = 32;
    size_t n = 0;
    char *buf = (char *)utdb__malloc(cap);

#define JP_STR_GROW(need)                                                   \
    do {                                                                    \
        while (n + (need) + 1 > cap) {                                      \
            cap *= 2;                                                       \
            buf = (char *)utdb__realloc(buf, cap);                          \
        }                                                                   \
    } while (0)

    for (;;) {
        if (p->pos >= p->len) {           /* unterminated */
            utdb__free(buf);
            return 0;
        }
        unsigned char c = (unsigned char)p->src[p->pos];
        if (c == '"') {
            p->pos++;
            break;
        }
        if (c < 0x20) {                   /* raw control character */
            utdb__free(buf);
            return 0;
        }
        if (c == '\\') {
            p->pos++;
            if (p->pos >= p->len) { utdb__free(buf); return 0; }
            char e = p->src[p->pos++];
            switch (e) {
                case '"':  JP_STR_GROW(1); buf[n++] = '"';  break;
                case '\\': JP_STR_GROW(1); buf[n++] = '\\'; break;
                case '/':  JP_STR_GROW(1); buf[n++] = '/';  break;
                case 'n':  JP_STR_GROW(1); buf[n++] = '\n'; break;
                case 'r':  JP_STR_GROW(1); buf[n++] = '\r'; break;
                case 't':  JP_STR_GROW(1); buf[n++] = '\t'; break;
                case 'b':  JP_STR_GROW(1); buf[n++] = '\b'; break;
                case 'f':  JP_STR_GROW(1); buf[n++] = '\f'; break;
                case 'u': {
                    unsigned cp;
                    if (!jp_hex4(p, &cp)) { utdb__free(buf); return 0; }
                    if (cp >= 0xD800 && cp <= 0xDBFF) {
                        /* high surrogate: must be followed by \uDC00-\uDFFF */
                        if (p->pos + 6 > p->len ||
                            p->src[p->pos] != '\\' || p->src[p->pos + 1] != 'u') {
                            utdb__free(buf);
                            return 0;
                        }
                        p->pos += 2;
                        unsigned lo;
                        if (!jp_hex4(p, &lo) || lo < 0xDC00 || lo > 0xDFFF) {
                            utdb__free(buf);
                            return 0;
                        }
                        cp = 0x10000u + ((cp - 0xD800u) << 10) + (lo - 0xDC00u);
                    } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                        utdb__free(buf);   /* lone low surrogate */
                        return 0;
                    }
                    char utf8[4];
                    int ulen = jp_utf8_append(utf8, cp);
                    if (ulen <= 0) { utdb__free(buf); return 0; }
                    JP_STR_GROW((size_t)ulen);
                    memcpy(buf + n, utf8, (size_t)ulen);
                    n += (size_t)ulen;
                    break;
                }
                default:                   /* invalid escape */
                    utdb__free(buf);
                    return 0;
            }
        } else {
            JP_STR_GROW(1);
            buf[n++] = (char)c;
            p->pos++;
        }
    }
    JP_STR_GROW(0);
#undef JP_STR_GROW
    buf[n] = '\0';
    *out = buf;
    return 1;
}

static int jp_expect_lit(JParser *p, const char *lit, size_t n)
{
    if (p->pos + (int)n > p->len) return 0;
    if (memcmp(p->src + p->pos, lit, n) != 0) return 0;
    p->pos += (int)n;
    return 1;
}

/* Strict JSON number: -?(0|[1-9][0-9]*)(\.[0-9]+)?([eE][+-]?[0-9]+)?
 * Rejects leading zeros, empty fraction/exponent, overflow. */
static int jp_parse_number(JParser *p, UVal *out)
{
    jp_skip_ws(p);
    int start = p->pos;
    if (p->pos < p->len && p->src[p->pos] == '-') p->pos++;

    if (p->pos >= p->len) return 0;
    if (p->src[p->pos] == '0') {
        p->pos++;
    } else if (p->src[p->pos] >= '1' && p->src[p->pos] <= '9') {
        while (p->pos < p->len && p->src[p->pos] >= '0' && p->src[p->pos] <= '9')
            p->pos++;
    } else {
        return 0;
    }

    int is_float = 0;
    if (p->pos < p->len && p->src[p->pos] == '.') {
        is_float = 1;
        p->pos++;
        if (p->pos >= p->len || p->src[p->pos] < '0' || p->src[p->pos] > '9')
            return 0;
        while (p->pos < p->len && p->src[p->pos] >= '0' && p->src[p->pos] <= '9')
            p->pos++;
    }
    if (p->pos < p->len && (p->src[p->pos] == 'e' || p->src[p->pos] == 'E')) {
        is_float = 1;
        p->pos++;
        if (p->pos < p->len && (p->src[p->pos] == '+' || p->src[p->pos] == '-'))
            p->pos++;
        if (p->pos >= p->len || p->src[p->pos] < '0' || p->src[p->pos] > '9')
            return 0;
        while (p->pos < p->len && p->src[p->pos] >= '0' && p->src[p->pos] <= '9')
            p->pos++;
    }

    int tlen = p->pos - start;
    if (tlen <= 0 || tlen >= 64) return 0;
    char tmp[64];
    memcpy(tmp, p->src + start, (size_t)tlen);
    tmp[tlen] = '\0';

    if (is_float) {
        errno = 0;
        double d = strtod(tmp, NULL);
        if (errno == ERANGE && (d >= HUGE_VAL || d <= -HUGE_VAL)) return 0;
        if (isinf(d) || isnan(d)) return 0;
        *out = uval_dbl(d);
    } else {
        errno = 0;
        long long v = strtoll(tmp, NULL, 10);
        if (errno == ERANGE) return 0;   /* integer overflow */
        *out = uval_int(v);
    }
    return 1;
}

static int jp_parse_value(JParser *p, UVal *out);

/* Parse "{ key: value, ... }" into an existing document. */
static int jp_parse_object_fields(JParser *p, UDoc *doc)
{
    if (!jp_expect(p, '{')) return 0;
    if (!jp_enter(p)) return 0;

    if (jp_peek(p) == '}') {
        p->pos++;
        jp_leave(p);
        return 1;
    }
    for (;;) {
        char *key = NULL;
        if (!jp_parse_string(p, &key)) { jp_leave(p); return 0; }
        if (!jp_expect(p, ':')) {
            utdb__free(key);
            jp_leave(p);
            return 0;
        }
        UVal v;
        if (!jp_parse_value(p, &v)) {
            utdb__free(key);
            jp_leave(p);
            return 0;
        }
        /* store the parsed value (moves ownership of v) */
        UField *f;
        /* find-or-add without freeing an existing value twice */
        f = NULL;
        for (size_t i = 0; i < doc->count; i++) {
            if (strcmp(doc->fields[i].key, key) == 0) { f = &doc->fields[i]; break; }
        }
        if (f) {
            uval_free(&f->value);
            f->value = v;
        } else {
            if (doc->count >= doc->capacity) {
                doc->capacity *= 2;
                doc->fields = (UField *)utdb__realloc(
                    doc->fields, sizeof(UField) * doc->capacity);
            }
            f = &doc->fields[doc->count++];
            f->key = key;    /* ownership of key moves into the field */
            f->value = v;
            key = NULL;
        }
        utdb__free(key);

        if (jp_peek(p) == ',') {
            p->pos++;
        } else {
            break;
        }
    }
    if (!jp_expect(p, '}')) { jp_leave(p); return 0; }
    jp_leave(p);
    return 1;
}

/* Parse any JSON value. On success *out is an OWNED UVal. */
static int jp_parse_value(JParser *p, UVal *out)
{
    char c = jp_peek(p);

    if (c == '"') {
        char *s = NULL;
        if (!jp_parse_string(p, &s)) return 0;
        *out = uval_null();
        out->type = UTDB_STRING;
        out->str_val = s;
        return 1;
    }
    if (c == '-' || (c >= '0' && c <= '9')) {
        return jp_parse_number(p, out);
    }
    if (c == 't') {
        if (!jp_expect_lit(p, "true", 4)) return 0;
        *out = uval_bool(1);
        return 1;
    }
    if (c == 'f') {
        if (!jp_expect_lit(p, "false", 5)) return 0;
        *out = uval_bool(0);
        return 1;
    }
    if (c == 'n') {
        if (!jp_expect_lit(p, "null", 4)) return 0;
        *out = uval_null();
        return 1;
    }
    if (c == '{') {
        UDoc *child = udoc_new();
        if (!jp_parse_object_fields(p, child)) {
            udoc_free(child);
            return 0;
        }
        *out = uval_object(child);
        return 1;
    }
    if (c == '[') {
        if (!jp_expect(p, '[')) return 0;
        if (!jp_enter(p)) return 0;
        UVec *arr = uvec_new(sizeof(UVal));
        if (jp_peek(p) == ']') {
            p->pos++;
            jp_leave(p);
            *out = uval_array(arr);
            return 1;
        }
        for (;;) {
            UVal elem;
            if (!jp_parse_value(p, &elem)) {
                /* elements own their data: free the vector contents */
                for (int i = 0; i < uvec_size(arr); i++)
                    uval_free((UVal *)uvec_get(arr, i));
                uvec_free(arr);
                jp_leave(p);
                return 0;
            }
            uvec_add(arr, &elem);   /* moves ownership into the vector */
            if (jp_peek(p) == ',') {
                p->pos++;
            } else {
                break;
            }
        }
        if (!jp_expect(p, ']')) {
            for (int i = 0; i < uvec_size(arr); i++)
                uval_free((UVal *)uvec_get(arr, i));
            uvec_free(arr);
            jp_leave(p);
            return 0;
        }
        jp_leave(p);
        *out = uval_array(arr);
        return 1;
    }
    return 0;   /* anything else: invalid */
}

/* Parse a JSON array of objects into a collection.
 * Enforces the _id policy: positive unique integers; documents missing an
 * _id are repaired (auto-assigned). Returns 1 ok, 0 invalid file. */
static int jp_parse_array(JParser *p, UCollection *col)
{
    if (!jp_expect(p, '[')) return 0;
    if (!jp_enter(p)) return 0;

    if (jp_peek(p) == ']') {
        p->pos++;
        jp_leave(p);
        return 1;
    }

    for (;;) {
        UDoc *doc = udoc_new();
        if (!jp_parse_object_fields(p, doc)) {
            udoc_free(doc);
            jp_leave(p);
            return 0;
        }

        /* _id policy */
        if (udoc_has(doc, "_id")) {
            if (udoc_get_type(doc, "_id") != UTDB_INT) {
                udoc_free(doc);
                jp_leave(p);
                return 0; /* _id must be an integer */
            }
            long long idv = udoc_get_int(doc, "_id");
            if (idv < 1 || idv > 2147483647LL) {
                udoc_free(doc);
                jp_leave(p);
                return 0; /* _id must be a positive int */
            }
            doc->_id = (int)idv;
            for (size_t i = 0; i < col->count; i++) {
                if (col->docs[i]->_id == doc->_id) {
                    udoc_free(doc);
                    jp_leave(p);
                    return 0; /* duplicate _id (file edited by hand?) */
                }
            }
        } else {
            /* repair: missing _id gets the next auto-increment value */
            doc->_id = col->next_id++;
            udoc_set_int(doc, "_id", (long long)doc->_id);
        }

        /* Add directly (not via ucol_insert to preserve _id) */
        if (col->count >= col->capacity) {
            col->capacity *= 2;
            col->docs = (UDoc **)utdb__realloc(col->docs,
                                               sizeof(UDoc *) * col->capacity);
        }
        col->docs[col->count++] = doc;
        if (doc->_id >= col->next_id)
            col->next_id = doc->_id + 1;

        if (jp_peek(p) == ',') {
            p->pos++;
        } else {
            break;
        }
    }
    if (!jp_expect(p, ']')) { jp_leave(p); return 0; }
    jp_leave(p);
    return 1;
}

/* Skip any JSON value (used for unknown _meta members). */
static void jp_skip_value(JParser *p)
{
    char c = jp_peek(p);
    if (c == '"') {
        char *s = NULL;
        if (jp_parse_string(p, &s)) utdb__free(s);
        return;
    }
    if (c == '{' || c == '[') {
        char open = c;
        char close = (c == '{') ? '}' : ']';
        int depth = 0;
        while (p->pos < p->len) {
            char ch = p->src[p->pos];
            if (ch == open) depth++;
            else if (ch == close) {
                depth--;
                p->pos++;
                if (depth == 0) return;
                continue;
            }
            p->pos++;
        }
        return;
    }
    /* primitives: number / true / false / null */
    while (p->pos < p->len) {
        char ch = p->src[p->pos];
        if (ch == ',' || ch == '}' || ch == ']' || ch == ' ' ||
            ch == '\t' || ch == '\n' || ch == '\r')
            break;
        p->pos++;
    }
}

/* Parse the _meta.indexes registry:
 *   {"users": [{"fields": ["email"], "unique": true}], ...}
 * Appends specs to db (consumed later by utdb__indexes_restore). */
static int jp_parse_meta_indexes(JParser *p, UTinyDB *db)
{
    if (!jp_expect(p, '{')) return 0;
    if (!jp_enter(p)) return 0;
    if (jp_peek(p) == '}') { p->pos++; jp_leave(p); return 1; }
    for (;;) {
        char *col_name = NULL;
        if (!jp_parse_string(p, &col_name)) { jp_leave(p); return 0; }
        if (!jp_expect(p, ':') || !jp_expect(p, '[')) {
            utdb__free(col_name);
            jp_leave(p);
            return 0;
        }
        if (!jp_enter(p)) { utdb__free(col_name); return 0; }
        if (jp_peek(p) != ']') {
            for (;;) {
                if (!jp_expect(p, '{') || !jp_enter(p)) {
                    utdb__free(col_name);
                    jp_leave(p);
                    jp_leave(p);
                    return 0;
                }
                char **fields = NULL;
                size_t n_fields = 0;
                int unique = 0;
                int spec_ok = 1;
                if (jp_peek(p) != '}') {
                    for (;;) {
                        char *k = NULL;
                        if (!jp_parse_string(p, &k) ||
                            !jp_expect(p, ':')) {
                            utdb__free(k);
                            spec_ok = 0;
                            break;
                        }
                        if (strcmp(k, "fields") == 0) {
                            utdb__free(k);
                            if (!jp_expect(p, '[')) { spec_ok = 0; break; }
                            if (!jp_enter(p)) { spec_ok = 0; break; }
                            if (jp_peek(p) != ']') {
                                for (;;) {
                                    char *f = NULL;
                                    if (!jp_parse_string(p, &f)) {
                                        spec_ok = 0;
                                        break;
                                    }
                                    fields = (char **)utdb__realloc(
                                        fields, sizeof(char *) *
                                                (n_fields + 1));
                                    fields[n_fields++] = f;
                                    if (jp_peek(p) == ',') {
                                        p->pos++;
                                    } else {
                                        break;
                                    }
                                }
                            }
                            {
                                int arr_ok = jp_expect(p, ']');
                                jp_leave(p);   /* fields array */
                                if (!spec_ok || !arr_ok) {
                                    spec_ok = 0;
                                    break;
                                }
                            }
                        } else if (strcmp(k, "unique") == 0) {
                            utdb__free(k);
                            if (jp_peek(p) == 't') {
                                if (!jp_expect_lit(p, "true", 4))
                                    { spec_ok = 0; break; }
                                unique = 1;
                            } else if (jp_peek(p) == 'f') {
                                if (!jp_expect_lit(p, "false", 5))
                                    { spec_ok = 0; break; }
                                unique = 0;
                            } else { spec_ok = 0; break; }
                        } else {
                            utdb__free(k);
                            jp_skip_value(p);   /* void (best-effort) */
                        }
                        if (jp_peek(p) == ',') {
                            p->pos++;
                        } else {
                            break;
                        }
                    }
                }
                {
                    int spec_close = jp_expect(p, '}');
                    jp_leave(p);   /* spec object */
                    if (!spec_ok || !spec_close) {
                        for (size_t i = 0; i < n_fields; i++)
                            utdb__free(fields[i]);
                        utdb__free(fields);
                        utdb__free(col_name);
                        jp_leave(p);   /* collection array */
                        jp_leave(p);   /* indexes object */
                        return 0;
                    }
                }
                if (n_fields > 0) {
                    utdb__meta_index_add(db, col_name, fields,
                                         n_fields, unique);
                    /* ownership moved to the registry */
                } else {
                    for (size_t i = 0; i < n_fields; i++)
                        utdb__free(fields[i]);
                    utdb__free(fields);
                }
                if (jp_peek(p) == ',') {
                    p->pos++;
                } else {
                    break;
                }
            }
        }
        {
            int arr2 = jp_expect(p, ']');
            jp_leave(p);   /* collection array */
            if (!arr2) {
                utdb__free(col_name);
                jp_leave(p);   /* indexes object */
                return 0;
            }
        }
        utdb__free(col_name);
        if (jp_peek(p) == ',') {
            p->pos++;
        } else {
            break;
        }
    }
    if (!jp_expect(p, '}')) return 0;
    jp_leave(p);
    return 1;
}

/* Parse the _meta object: validates "version" against UTINYDB_FORMAT_VERSION.
 * Returns 1 ok, 0 unsupported/invalid. */
static int jp_parse_meta(JParser *p, UTinyDB *db)
{
    if (!jp_expect(p, '{')) return 0;
    if (!jp_enter(p)) return 0;
    if (jp_peek(p) == '}') {
        p->pos++;
        jp_leave(p);
        return 1;
    }
    long long version = 1;
    for (;;) {
        char *key = NULL;
        if (!jp_parse_string(p, &key)) { jp_leave(p); return 0; }
        if (!jp_expect(p, ':')) {
            utdb__free(key);
            jp_leave(p);
            return 0;
        }
        if (strcmp(key, "version") == 0) {
            UVal v;
            int ok = jp_parse_number(p, &v);
            if (ok && v.type == UTDB_INT) version = v.int_val;
            utdb__free(key);
            if (!ok || v.type != UTDB_INT) { jp_leave(p); return 0; }
        } else if (strcmp(key, "indexes") == 0) {
            utdb__free(key);
            if (!jp_parse_meta_indexes(p, db)) { jp_leave(p); return 0; }
        } else {
            utdb__free(key);
            jp_skip_value(p);
        }
        if (jp_peek(p) == ',') {
            p->pos++;
        } else {
            break;
        }
    }
    if (!jp_expect(p, '}')) { jp_leave(p); return 0; }
    jp_leave(p);
    if (version < 1 || version > utdb__max_supported_version()) return 0;
    db->version = (int)version;   /* live version (python version) */
    return 1;
}

int utinydb__json_parse(UTinyDB *db, const char *json)
{
    if (!db || !json) return 0;
    JParser p;
    p.src = json;
    p.pos = 0;
    p.len = (int)strlen(json);
    p.depth = 0;

    /* empty / whitespace-only file = empty database */
    while (p.pos < p.len) {
        char c = p.src[p.pos];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') p.pos++;
        else break;
    }
    if (p.pos >= p.len) {
        db->last_error = UTINYDB_OK;
        return 1;
    }

    if (!jp_expect(&p, '{')) {
        db->last_error = UTINYDB_ERR_JSON;
        return 0;
    }

    if (jp_peek(&p) == '}') {
        p.pos++;
        db->last_error = UTINYDB_OK;
        return 1;
    }

    for (;;) {
        char c = jp_peek(&p);
        /* a value must be a key here: '}' right after a comma is a
         * trailing comma (rejected), '}' as the first char is handled
         * by the empty-object case above */
        if (c != '"') {
            db->last_error = UTINYDB_ERR_JSON;
            return 0;
        }
        char *col_name = NULL;
        if (!jp_parse_string(&p, &col_name)) {
            db->last_error = UTINYDB_ERR_JSON;
            return 0;
        }
        if (!jp_expect(&p, ':')) {
            utdb__free(col_name);
            db->last_error = UTINYDB_ERR_JSON;
            return 0;
        }

        int ok;
        if (strcmp(col_name, "_meta") == 0) {
            ok = jp_parse_meta(&p, db);
            if (!ok) {
                db->last_error = UTINYDB_ERR_VERSION;
                utdb__free(col_name);
                return 0;
            }
        } else {
            UCollection *col = utinydb_collection(db, col_name);
            if (!col) {
                /* reserved or invalid collection name */
                utdb__free(col_name);
                return 0; /* last_error set by utinydb_collection */
            }
            ok = jp_parse_array(&p, col);
            if (!ok) {
                db->last_error = UTINYDB_ERR_INVALID;
                utdb__free(col_name);
                return 0;
            }
        }
        utdb__free(col_name);

        if (jp_peek(&p) == ',') {
            p.pos++;
        } else {
            break;
        }
    }

    if (!jp_expect(&p, '}')) {
        db->last_error = UTINYDB_ERR_JSON;
        return 0;
    }
    /* refuse trailing garbage */
    while (p.pos < p.len) {
        char c = p.src[p.pos];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') p.pos++;
        else {
            db->last_error = UTINYDB_ERR_JSON;
            return 0;
        }
    }
    /* Eager index restore from _meta.indexes (python
     * Collection._restore_indexes) — a unique violation in the file
     * fails the open with ERR_CONSTRAINT (python ConstraintError). */
    utdb__indexes_restore(db);
    if (db->last_error == UTINYDB_ERR_CONSTRAINT) return 0;
    db->last_error = UTINYDB_OK;
    return 1;
}

/* ============================================================
 * JSON Writer
 * ============================================================ */

typedef struct {
    char  *buf;
    int    len;
    int    cap;
} JBuf;

static JBuf jb_new(void)
{
    JBuf b;
    b.cap = 1024;
    b.buf = (char *)utdb__malloc((size_t)b.cap);
    b.buf[0] = '\0';
    b.len = 0;
    return b;
}

static void jb_ensure(JBuf *b, int extra)
{
    while (b->len + extra + 1 > b->cap) {
        b->cap *= 2;
        b->buf = (char *)utdb__realloc(b->buf, (size_t)b->cap);
    }
}

static void jb_append(JBuf *b, const char *s)
{
    int sl = (int)strlen(s);
    jb_ensure(b, sl);
    memcpy(b->buf + b->len, s, (size_t)sl);
    b->len += sl;
    b->buf[b->len] = '\0';
}

static void jb_append_char(JBuf *b, char c)
{
    jb_ensure(b, 1);
    b->buf[b->len++] = c;
    b->buf[b->len] = '\0';
}

static void jb_indent(JBuf *b, int level, int pretty)
{
    if (!pretty) return;
    for (int i = 0; i < level * 2; i++)
        jb_append_char(b, ' ');
}

static void jb_nl(JBuf *b, int pretty)
{
    if (pretty) jb_append_char(b, '\n');
}

static void jb_write_doc(JBuf *b, const UDoc *doc, int indent, int pretty);

/* Write a JSON-escaped string */
static void jb_write_string(JBuf *b, const char *s)
{
    jb_append_char(b, '"');
    if (s) {
        for (const char *p = s; *p; p++) {
            switch (*p) {
                case '"':  jb_append(b, "\\\""); break;
                case '\\': jb_append(b, "\\\\"); break;
                case '\n': jb_append(b, "\\n"); break;
                case '\r': jb_append(b, "\\r"); break;
                case '\t': jb_append(b, "\\t"); break;
                case '\b': jb_append(b, "\\b"); break;
                case '\f': jb_append(b, "\\f"); break;
                default:
                    if ((unsigned char)*p < 0x20) {
                        char esc[8];
                        usnprintf(esc, sizeof(esc), "\\u%04x", (unsigned char)*p);
                        jb_append(b, esc);
                    } else {
                        jb_append_char(b, *p);
                    }
            }
        }
    }
    jb_append_char(b, '"');
}

static void jb_write_value(JBuf *b, const UVal *v, int indent, int pretty)
{
    char num[64];
    switch (v->type) {
        case UTDB_NULL:
            jb_append(b, "null");
            break;
        case UTDB_BOOL:
            jb_append(b, v->bool_val ? "true" : "false");
            break;
        case UTDB_INT:
            usnprintf(num, sizeof(num), "%lld", v->int_val);
            jb_append(b, num);
            break;
        case UTDB_DOUBLE:
            usnprintf(num, sizeof(num), "%.17g", v->dbl_val);
            jb_append(b, num);
            break;
        case UTDB_STRING:
            jb_write_string(b, v->str_val);
            break;
        case UTDB_OBJECT:
            if (v->obj_val) jb_write_doc(b, v->obj_val, indent, pretty);
            else jb_append(b, "null");
            break;
        case UTDB_ARRAY:
            jb_append_char(b, '[');
            if (v->arr_val && uvec_size(v->arr_val) > 0) {
                jb_nl(b, pretty);
                for (int i = 0; i < uvec_size(v->arr_val); i++) {
                    if (i > 0) {
                        jb_append_char(b, ',');
                        jb_nl(b, pretty);
                    }
                    jb_indent(b, indent + 1, pretty);
                    jb_write_value(b, (const UVal *)uvec_get(v->arr_val, i),
                                   indent + 1, pretty);
                }
                jb_nl(b, pretty);
                jb_indent(b, indent, pretty);
            }
            jb_append_char(b, ']');
            break;
    }
}

static void jb_write_doc(JBuf *b, const UDoc *doc, int indent, int pretty)
{
    jb_append_char(b, '{');
    jb_nl(b, pretty);

    int first = 1;
    for (size_t i = 0; i < doc->count; i++) {
        const UField *f = &doc->fields[i];
        if (!first) {
            jb_append_char(b, ',');
            jb_nl(b, pretty);
        }
        jb_indent(b, indent + 1, pretty);
        jb_write_string(b, f->key);
        jb_append(b, pretty ? ": " : ":");
        jb_write_value(b, &f->value, indent + 1, pretty);
        first = 0;
    }

    jb_nl(b, pretty);
    jb_indent(b, indent, pretty);
    jb_append_char(b, '}');
}

char *utinydb__json_write(UTinyDB *db, int pretty)
{
    if (!db) return NULL;
    JBuf b = jb_new();

    jb_append_char(&b, '{');
    jb_nl(&b, pretty);

    /* _meta — format version (always written first) */
    jb_indent(&b, 1, pretty);
    jb_append(&b, "\"_meta\": {");
    jb_nl(&b, pretty);
    jb_indent(&b, 2, pretty);
    {
        char ver[32];
        usnprintf(ver, sizeof(ver), "\"version\": %d,", db->version);
        jb_append(&b, ver);
    }
    jb_nl(&b, pretty);
    /* _meta.indexes — live registry (python DEFAULT_META shape) */
    jb_indent(&b, 2, pretty);
    jb_append(&b, "\"indexes\": {");
    {
        int first = 1;
        for (size_t c = 0; c < db->col_count; c++) {
            if (ucol_indexes(db->collections[c], NULL, 0) == 0)
                continue;
            if (!first) jb_append_char(&b, ',');
            first = 0;
            jb_nl(&b, pretty);
            jb_indent(&b, 3, pretty);
            char nm[512];
            int w = snprintf(nm, sizeof(nm), "\"%s\": ",
                             db->collections[c]->name);
            if (w > 0) jb_append(&b, nm);
            char *spec = utdb__indexes_json(db->collections[c], pretty, 3);
            jb_append(&b, spec);
            utdb__free(spec);
        }
        if (!first) { jb_nl(&b, pretty); jb_indent(&b, 2, pretty); }
    }
    jb_append_char(&b, '}');
    jb_nl(&b, pretty);
    jb_indent(&b, 1, pretty);
    jb_append_char(&b, '}');

    for (size_t c = 0; c < db->col_count; c++) {
        UCollection *col = db->collections[c];
        jb_append_char(&b, ',');
        jb_nl(&b, pretty);
        jb_indent(&b, 1, pretty);
        jb_write_string(&b, col->name);
        jb_append(&b, pretty ? ": [" : ":[");
        jb_nl(&b, pretty);

        for (size_t d = 0; d < col->count; d++) {
            if (d > 0) {
                jb_append_char(&b, ',');
                jb_nl(&b, pretty);
            }
            jb_indent(&b, 2, pretty);
            jb_write_doc(&b, col->docs[d], 2, pretty);
        }

        jb_nl(&b, pretty);
        jb_indent(&b, 1, pretty);
        jb_append_char(&b, ']');
    }

    jb_nl(&b, pretty);
    jb_append_char(&b, '}');
    jb_nl(&b, pretty);

    return b.buf;
}

/* ============================================================
 * Single-document helpers (JSONL)
 * ============================================================ */

UDoc *utinydb__json_parse_doc(const char *json)
{
    if (!json) return NULL;
    JParser p;
    p.src = json;
    p.pos = 0;
    p.len = (int)strlen(json);
    p.depth = 0;

    jp_skip_ws(&p);
    if (p.pos >= p.len) return NULL;

    UDoc *doc = udoc_new();
    if (!jp_parse_object_fields(&p, doc)) {
        udoc_free(doc);
        return NULL;
    }
    jp_skip_ws(&p);
    if (p.pos != p.len) {           /* trailing garbage */
        udoc_free(doc);
        return NULL;
    }
    /* sync the _id member when the field is a valid positive int */
    long long idv;
    if (udoc_try_get_int(doc, "_id", &idv) &&
        idv >= 1 && idv <= 2147483647LL) {
        doc->_id = (int)idv;
    }
    return doc;
}

char *utinydb__json_write_doc(const UDoc *doc)
{
    if (!doc) return NULL;
    JBuf b = jb_new();
    jb_write_doc(&b, doc, 0, 0);
    return b.buf;
}
