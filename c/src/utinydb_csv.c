/*
 * utinydb_csv.c — RFC 4180 CSV import/export (utdb-csv spec v1).
 *
 * Writing: UTF-8, CRLF endings (final CRLF included), optional header,
 * minimal quoting, columns = union of fields with _id first.
 * Reading: CR/LF/CRLF, BOM ignored, blank lines skipped, last record
 * without terminator accepted, quoted cells preserved verbatim.
 * Import is atomic: parse everything first, mutate the collection only
 * after the whole text validated.
 */

#include "utinydb.h"
#include "utinydb_internal.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================ *
 * Growable byte buffer
 * ============================================================ */

typedef struct {
    char  *p;
    size_t len;
    size_t cap;
} CsvBuf;

static void cb_init(CsvBuf *b)
{
    b->cap = 128;
    b->len = 0;
    b->p = utdb__malloc(b->cap);
    b->p[0] = '\0';
}

static void cb_reserve(CsvBuf *b, size_t extra)
{
    if (b->len + extra + 1 <= b->cap) return;
    size_t cap = b->cap;
    while (cap < b->len + extra + 1) cap *= 2;
    b->p = utdb__realloc(b->p, cap);
    b->cap = cap;
}

static void cb_putc(CsvBuf *b, char c)
{
    cb_reserve(b, 1);
    b->p[b->len++] = c;
    b->p[b->len] = '\0';
}

static void cb_puts(CsvBuf *b, const char *s, size_t n)
{
    cb_reserve(b, n);
    memcpy(b->p + b->len, s, n);
    b->len += n;
    b->p[b->len] = '\0';
}

static void cb_free(CsvBuf *b)
{
    utdb__free(b->p);
    b->p = NULL;
    b->len = b->cap = 0;
}

/* ============================================================ *
 * Options
 * ============================================================ */

void utinydb_csv_options_default(UtCsvOptions *opts)
{
    if (!opts) return;
    opts->delimiter = NULL;
    opts->header = 1;
    opts->infer_types = 1;
    opts->escape_formulas = 0;
    opts->bom = 0;
}

static char csv_delim(const UtCsvOptions *o)
{
    if (o && o->delimiter && o->delimiter[0] != '\0') return o->delimiter[0];
    return ',';
}

/* ============================================================ *
 * Number grammar / scalar lookalikes
 * ============================================================ */

/* JSON-style number scan: -?(0|[1-9][0-9]*)(.\d+)?([eE][+-]?\d+)?
 * Returns 0 = not a number, 1 = integer, 2 = float (fraction or
 * exponent present). Leading zeros are NOT numbers. */
static int csv_scan_number(const char *s, size_t len)
{
    size_t i = 0;
    if (i < len && s[i] == '-') i++;
    if (i >= len) return 0;
    if (s[i] == '0') {
        i++;
        if (i < len && isdigit((unsigned char)s[i])) return 0;
    } else if (s[i] >= '1' && s[i] <= '9') {
        while (i < len && isdigit((unsigned char)s[i])) i++;
    } else {
        return 0;
    }
    int is_float = 0;
    if (i < len && s[i] == '.') {
        i++;
        if (i >= len || !isdigit((unsigned char)s[i])) return 0;
        while (i < len && isdigit((unsigned char)s[i])) i++;
        is_float = 1;
    }
    if (i < len && (s[i] == 'e' || s[i] == 'E')) {
        i++;
        if (i < len && (s[i] == '+' || s[i] == '-')) i++;
        if (i >= len || !isdigit((unsigned char)s[i])) return 0;
        while (i < len && isdigit((unsigned char)s[i])) i++;
        is_float = 1;
    }
    if (i != len) return 0;
    return is_float ? 2 : 1;
}

/* Would an UNQUOTED cell with this text fail to stay a string? */
static int csv_looks_scalar(const char *s, size_t len)
{
    if (len == 0) return 1;
    if ((len == 4 && (memcmp(s, "true", 4) == 0 ||
                      memcmp(s, "True", 4) == 0)) ||
        (len == 5 && (memcmp(s, "false", 5) == 0 ||
                      memcmp(s, "False", 5) == 0)))
        return 1;
    if (csv_scan_number(s, len) != 0) return 1;
    if (s[0] == '{' || s[0] == '[' || s[0] == '\'') return 1;
    return 0;
}

/* ============================================================ *
 * JSON rendering (nested values become cell text)
 * ============================================================ */

static void csv_json_string(CsvBuf *b, const char *s)
{
    cb_putc(b, '"');
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        unsigned char c = *p;
        if (c == '"' || c == '\\') { cb_putc(b, '\\'); cb_putc(b, (char)c); }
        else if (c == '\n') { cb_puts(b, "\\n", 2); }
        else if (c == '\r') { cb_puts(b, "\\r", 2); }
        else if (c == '\t') { cb_puts(b, "\\t", 2); }
        else if (c < 0x20) {
            char esc[8];
            snprintf(esc, sizeof esc, "\\u%04x", (unsigned)c);
            cb_puts(b, esc, 6);
        } else {
            cb_putc(b, (char)c);
        }
    }
    cb_putc(b, '"');
}

static void csv_json_val(CsvBuf *b, const UVal *v);

static void csv_json_doc(CsvBuf *b, const UDoc *doc)
{
    cb_putc(b, '{');
    for (size_t i = 0; i < udoc_field_count(doc); i++) {
        const UField *f = udoc_field_at(doc, i);
        if (i) cb_putc(b, ',');
        csv_json_string(b, f->key);
        cb_putc(b, ':');
        csv_json_val(b, &f->value);
    }
    cb_putc(b, '}');
}

static void csv_json_val(CsvBuf *b, const UVal *v)
{
    char tmp[64];
    switch (v->type) {
    case UTDB_NULL:   cb_puts(b, "null", 4); break;
    case UTDB_BOOL:   cb_puts(b, v->bool_val ? "true" : "false",
                             v->bool_val ? 4 : 5); break;
    case UTDB_INT:
        snprintf(tmp, sizeof tmp, "%lld", v->int_val);
        cb_puts(b, tmp, strlen(tmp));
        break;
    case UTDB_DOUBLE:
        snprintf(tmp, sizeof tmp, "%.17g", v->dbl_val);
        cb_puts(b, tmp, strlen(tmp));
        break;
    case UTDB_STRING: csv_json_string(b, v->str_val); break;
    case UTDB_OBJECT: csv_json_doc(b, v->obj_val); break;
    case UTDB_ARRAY: {
        int n = uvec_size(v->arr_val);
        cb_putc(b, '[');
        for (int i = 0; i < n; i++) {
            if (i) cb_putc(b, ',');
            csv_json_val(b, (const UVal *)uvec_get(v->arr_val, i));
        }
        cb_putc(b, ']');
        break;
    }
    }
}

/* ============================================================ *
 * Cell formatting (export)
 * ============================================================ */

static int csv_has_byte(const char *s, size_t len, char c)
{
    for (size_t i = 0; i < len; i++)
        if (s[i] == c) return 1;
    return 0;
}

/* Shortest %.15g that round-trips, falling back to %.17g; ensure the
 * text keeps a fraction or exponent so it re-parses as a float. */
static void csv_format_double(char *out, size_t n, double d)
{
    snprintf(out, n, "%.15g", d);
    if (strtod(out, NULL) != d) snprintf(out, n, "%.17g", d);
    if (!strpbrk(out, ".eE") && strlen(out) + 3 < n) {
        strcat(out, ".0");
    }
}

/* Write one string value as a (possibly quoted) CSV cell. */
static void csv_put_string(CsvBuf *b, const char *s, size_t len,
                           char d, int escape)
{
    const char *text = s;
    size_t tlen = len;
    char *prefixed = NULL;
    if (escape && len > 0 &&
        (s[0] == '=' || s[0] == '+' || s[0] == '-' || s[0] == '@' ||
         s[0] == '\t' || s[0] == '\r' || s[0] == '\n')) {
        prefixed = utdb__malloc(len + 2);
        prefixed[0] = '\'';
        memcpy(prefixed + 1, s, len);
        prefixed[len + 1] = '\0';
        text = prefixed;
        tlen = len + 1;
    }
    int quote = csv_has_byte(text, tlen, d) || csv_has_byte(text, tlen, '"') ||
                csv_has_byte(text, tlen, '\n') || csv_has_byte(text, tlen, '\r') ||
                csv_looks_scalar(text, tlen);
    if (quote) {
        cb_putc(b, '"');
        for (size_t i = 0; i < tlen; i++) {
            if (text[i] == '"') cb_putc(b, '"');
            cb_putc(b, text[i]);
        }
        cb_putc(b, '"');
    } else {
        cb_puts(b, text, tlen);
    }
    utdb__free(prefixed);
}

static void csv_put_value(CsvBuf *b, const UVal *v, char d, int escape)
{
    char tmp[64];
    if (!v) return;                       /* missing cell -> empty */
    switch (v->type) {
    case UTDB_NULL:   break;              /* null -> empty cell */
    case UTDB_BOOL:
        cb_puts(b, v->bool_val ? "true" : "false", v->bool_val ? 4 : 5);
        break;
    case UTDB_INT:
        snprintf(tmp, sizeof tmp, "%lld", v->int_val);
        cb_puts(b, tmp, strlen(tmp));
        break;
    case UTDB_DOUBLE:
        if (isfinite(v->dbl_val)) {
            csv_format_double(tmp, sizeof tmp, v->dbl_val);
            cb_puts(b, tmp, strlen(tmp));
        }
        break;                            /* non-finite -> empty cell */
    case UTDB_STRING:
        csv_put_string(b, v->str_val, strlen(v->str_val), d, escape);
        break;
    case UTDB_OBJECT:
    case UTDB_ARRAY: {
        CsvBuf j;
        cb_init(&j);
        csv_json_val(&j, v);
        csv_put_string(b, j.p, j.len, d, escape);
        cb_free(&j);
        break;
    }
    }
}

/* ============================================================ *
 * Columns (union of fields, _id first)
 * ============================================================ */

typedef struct {
    char **names;
    size_t n;
    size_t cap;
} CsvCols;

static void cols_add(CsvCols *c, const char *name)
{
    for (size_t i = 0; i < c->n; i++)
        if (strcmp(c->names[i], name) == 0) return;
    if (c->n == c->cap) {
        size_t cap = c->cap ? c->cap * 2 : 8;
        c->names = utdb__realloc(c->names, cap * sizeof *c->names);
        c->cap = cap;
    }
    c->names[c->n++] = utdb__strdup(name);
}

static void cols_free(CsvCols *c)
{
    for (size_t i = 0; i < c->n; i++) utdb__free(c->names[i]);
    utdb__free(c->names);
    c->names = NULL;
    c->n = c->cap = 0;
}

static void csv_collect_columns(const UCollection *col, CsvCols *out)
{
    out->names = NULL;
    out->n = out->cap = 0;
    if (col->count == 0) return;
    cols_add(out, "_id");
    for (size_t i = 0; i < col->count; i++)
        for (size_t j = 0; j < udoc_field_count(col->docs[i]); j++) {
            const UField *f = udoc_field_at(col->docs[i], j);
            if (strcmp(f->key, "_id") != 0) cols_add(out, f->key);
        }
}

/* ============================================================ *
 * Export
 * ============================================================ */

char *ucol_to_csv(const UCollection *col, const UtCsvOptions *opts)
{
    if (!col) return NULL;
    UtCsvOptions def;
    if (!opts) {
        utinydb_csv_options_default(&def);
        opts = &def;
    }
    char d = csv_delim(opts);
    CsvCols cols;
    CsvBuf out;
    cb_init(&out);
    UCOL_LOCK(col);
    csv_collect_columns(col, &cols);

    if (opts->bom) cb_puts(&out, "\xef\xbb\xbf", 3);
    if (opts->header && cols.n > 0) {
        for (size_t i = 0; i < cols.n; i++) {
            if (i) cb_putc(&out, d);
            csv_put_string(&out, cols.names[i], strlen(cols.names[i]), d, 0);
        }
        cb_puts(&out, "\r\n", 2);
    }
    for (size_t r = 0; r < col->count; r++) {
        const UDoc *doc = col->docs[r];
        for (size_t i = 0; i < cols.n; i++) {
            if (i) cb_putc(&out, d);
            if (strcmp(cols.names[i], "_id") == 0) {
                char idbuf[16];
                int m = snprintf(idbuf, sizeof idbuf, "%d", doc->_id);
                if (m > 0) cb_puts(&out, idbuf, (size_t)m);
            } else {
                const UVal *v = NULL;
                for (size_t j = 0; j < udoc_field_count(doc); j++) {
                    const UField *f = udoc_field_at(doc, j);
                    if (strcmp(f->key, cols.names[i]) == 0) {
                        v = &f->value;
                        break;
                    }
                }
                csv_put_value(&out, v, d, opts->escape_formulas);
            }
        }
        cb_puts(&out, "\r\n", 2);
    }
    cols_free(&cols);
    UCOL_UNLOCK(col);
    return out.p;
}

int ucol_export_csv(const UCollection *col, const char *path,
                    const UtCsvOptions *opts)
{
    if (!col || !path) return 0;
    char *text = ucol_to_csv(col, opts);
    if (!text) return 0;
    FILE *f = fopen(path, "wb");
    if (!f) {
        utdb__free(text);
        return 0;
    }
    size_t n = strlen(text);
    int ok = fwrite(text, 1, n, f) == n;
    utdb__free(text);
    if (fclose(f) != 0) ok = 0;
    return ok;
}

/* ============================================================ *
 * Parser — records of (value, was_quoted) cells
 * ============================================================ */

typedef struct {
    char **vals;
    char  *quoted;
    size_t n;
    size_t cap;
} CsvCells;

typedef struct {
    CsvCells *recs;
    size_t n;
    size_t cap;
} CsvRecords;

static void cells_init(CsvCells *c)
{
    c->vals = NULL;
    c->quoted = NULL;
    c->n = c->cap = 0;
}

static void cells_push(CsvCells *c, const char *val, size_t len, int quoted)
{
    if (c->n == c->cap) {
        size_t cap = c->cap ? c->cap * 2 : 8;
        c->vals = utdb__realloc(c->vals, cap * sizeof *c->vals);
        c->quoted = utdb__realloc(c->quoted, cap);
        c->cap = cap;
    }
    char *copy = utdb__malloc(len + 1);
    memcpy(copy, val, len);
    copy[len] = '\0';
    c->vals[c->n] = copy;
    c->quoted[c->n] = (char)(quoted ? 1 : 0);
    c->n++;
}

static void cells_free(CsvCells *c)
{
    for (size_t i = 0; i < c->n; i++) utdb__free(c->vals[i]);
    utdb__free(c->vals);
    utdb__free(c->quoted);
    c->vals = NULL;
    c->quoted = NULL;
    c->n = c->cap = 0;
}

static void recs_free(CsvRecords *r)
{
    for (size_t i = 0; i < r->n; i++) cells_free(&r->recs[i]);
    utdb__free(r->recs);
    r->recs = NULL;
    r->n = r->cap = 0;
}

static void recs_push_empty(CsvRecords *r)
{
    if (r->n == r->cap) {
        size_t cap = r->cap ? r->cap * 2 : 8;
        r->recs = utdb__realloc(r->recs, cap * sizeof *r->recs);
        r->cap = cap;
    }
    cells_init(&r->recs[r->n]);
    r->n++;
}

/* Parse CSV text. Returns 0 on success, -1 on an unterminated quote. */
static int csv_parse(const char *text, char d, CsvRecords *out)
{
    out->recs = NULL;
    out->n = out->cap = 0;
    if (text[0] == '\xef' && text[1] == '\xbb' && text[2] == '\xbf')
        text += 3;
    size_t n = strlen(text);
    size_t i = 0;
    while (i < n) {
        char c = text[i];
        if (c == '\r' || c == '\n') {      /* blank line: skip */
            if (c == '\r') {
                i++;
                if (i < n && text[i] == '\n') i++;
            } else {
                i++;
            }
            continue;
        }
        recs_push_empty(out);
        CsvCells *cells = &out->recs[out->n - 1];
        for (;;) {
            if (i < n && text[i] == '"') {
                i++;
                CsvBuf buf;
                cb_init(&buf);
                int closed = 0;
                while (i < n) {
                    if (text[i] == '"') {
                        if (i + 1 < n && text[i + 1] == '"') {
                            cb_putc(&buf, '"');
                            i += 2;
                            continue;
                        }
                        i++;
                        closed = 1;
                        break;
                    }
                    cb_putc(&buf, text[i]);
                    i++;
                }
                if (!closed) {             /* unterminated quoted field */
                    cb_free(&buf);
                    return -1;
                }
                /* lenient: swallow stray chars after the closing quote */
                while (i < n && text[i] != d && text[i] != '\r' &&
                       text[i] != '\n')
                    i++;
                cells_push(cells, buf.p, buf.len, 1);
                cb_free(&buf);
            } else {
                size_t start = i;
                while (i < n && text[i] != d && text[i] != '\r' &&
                       text[i] != '\n')
                    i++;
                cells_push(cells, text + start, i - start, 0);
            }
            if (i < n && text[i] == d) {
                i++;
                continue;
            }
            break;
        }
        if (i < n) {
            if (text[i] == '\r') {
                i++;
                if (i < n && text[i] == '\n') i++;
            } else if (text[i] == '\n') {
                i++;
            }
        }
    }
    return 0;
}

/* ============================================================ *
 * Cell -> value (inference)
 * ============================================================ */

static void csv_set_cell(UDoc *doc, const char *key, const char *val,
                         int quoted, int infer)
{
    if (quoted) {                          /* quoted field is always str */
        udoc_set_str(doc, key, val);
        return;
    }
    if (val[0] == '\0') {                  /* unquoted empty -> null */
        udoc_set_null(doc, key);
        return;
    }
    if (!infer) {
        udoc_set_str(doc, key, val);
        return;
    }
    size_t len = strlen(val);
    if ((len == 4 && (memcmp(val, "true", 4) == 0 ||
                      memcmp(val, "True", 4) == 0))) {
        udoc_set_bool(doc, key, 1);
        return;
    }
    if ((len == 5 && (memcmp(val, "false", 5) == 0 ||
                      memcmp(val, "False", 5) == 0))) {
        udoc_set_bool(doc, key, 0);
        return;
    }
    int kind = csv_scan_number(val, len);
    if (kind == 1) {
        errno = 0;
        char *end = NULL;
        long long v = strtoll(val, &end, 10);
        if (errno != ERANGE && end && *end == '\0') {
            udoc_set_int(doc, key, v);
            return;
        }
    } else if (kind == 2) {
        char *end = NULL;
        double v = strtod(val, &end);
        if (end && *end == '\0' && isfinite(v)) {
            udoc_set_dbl(doc, key, v);
            return;
        }
    }
    udoc_set_str(doc, key, val);
}

/* ============================================================ *
 * Import (atomic)
 * ============================================================ */

static int csv_id_taken(const UCollection *col, int id, const int *used,
                        size_t nused)
{
    for (size_t i = 0; i < nused; i++)
        if (used[i] == id) return 1;
    for (size_t i = 0; i < col->count; i++)
        if (col->docs[i]->_id == id) return 1;
    return 0;
}

int ucol_from_csv(UCollection *col, const char *text, const UtCsvOptions *opts)
{
    if (!col || !text) return -1;
    UtCsvOptions def;
    if (!opts) {
        utinydb_csv_options_default(&def);
        opts = &def;
    }
    char d = csv_delim(opts);

    CsvRecords recs;
    if (csv_parse(text, d, &recs) != 0) {
        recs_free(&recs);
        return -1;
    }
    if (recs.n == 0) {                     /* empty file: nothing to do */
        recs_free(&recs);
        return 0;
    }
    if (!opts->header) {                   /* header row required */
        recs_free(&recs);
        return -1;
    }

    /* --- header --- */
    CsvCells *hdr = &recs.recs[0];
    CsvCols cols;
    cols.names = NULL;
    cols.n = cols.cap = 0;
    for (size_t i = 0; i < hdr->n; i++) {
        if (hdr->vals[i][0] == '\0') goto bad_header;
        for (size_t j = 0; j < cols.n; j++)
            if (strcmp(cols.names[j], hdr->vals[i]) == 0) goto bad_header;
        cols_add(&cols, hdr->vals[i]);
    }

    /* --- build all documents (no mutation yet) --- */
    size_t nrows = recs.n - 1;
    UDoc **docs = nrows ? utdb__malloc(nrows * sizeof *docs) : NULL;
    size_t ndocs = 0;
    for (size_t r = 0; r < nrows; r++) {
        CsvCells *cells = &recs.recs[r + 1];
        if (cells->n > cols.n) goto bad_row;   /* too many cells */
        UDoc *doc = udoc_new();
        for (size_t i = 0; i < cols.n; i++) {
            if (i < cells->n)
                csv_set_cell(doc, cols.names[i], cells->vals[i],
                             cells->quoted[i] != 0, opts->infer_types);
            else
                udoc_set_null(doc, cols.names[i]);   /* short row -> null */
        }
        docs[ndocs++] = doc;
    }
    recs_free(&recs);
    cols_free(&cols);

    /* --- apply: ids first, then insert (single lock, one save) --- */
    int *used = ndocs ? utdb__malloc(ndocs * sizeof *used) : NULL;
    size_t nused = 0;
    UCOL_LOCK(col);
    for (size_t r = 0; r < ndocs; r++) {
        UDoc *doc = docs[r];
        long long given = 0;
        int has_id = udoc_try_get_int(doc, "_id", &given) &&
                     given >= 1 && given <= INT_MAX;
        if (has_id && !csv_id_taken(col, (int)given, used, nused)) {
            int id = (int)given;
            doc->_id = id;
            udoc_set_int(doc, "_id", given);
            used[nused++] = id;
            if (id >= col->next_id) col->next_id = id + 1;
        } else {
            udoc_remove_field(doc, "_id");     /* invalid/dup -> auto id */
            doc->_id = col->next_id++;
            udoc_set_int(doc, "_id", (long long)doc->_id);
            used[nused++] = doc->_id;
        }
        if (col->count == col->capacity) {
            size_t cap = col->capacity ? col->capacity * 2 : 8;
            col->docs = utdb__realloc(col->docs, cap * sizeof *col->docs);
            col->capacity = cap;
        }
        col->docs[col->count++] = doc;
    }
    if (ndocs > 0)
        utdb__cache_invalidate((UTinyDB *)col->db, col->name);
    utdb__auto_save((UTinyDB *)col->db);
    UCOL_UNLOCK(col);
    utdb__free(used);
    utdb__free(docs);
    return (int)ndocs;

bad_row:
    for (size_t i = 0; i < ndocs; i++) udoc_free(docs[i]);
    utdb__free(docs);
    cols_free(&cols);
    recs_free(&recs);
    return -1;

bad_header:
    cols_free(&cols);
    recs_free(&recs);
    return -1;
}

int ucol_import_csv(UCollection *col, const char *path,
                    const UtCsvOptions *opts)
{
    if (!col || !path) return -1;
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    CsvBuf buf;
    cb_init(&buf);
    char chunk[4096];
    size_t got;
    while ((got = fread(chunk, 1, sizeof chunk, f)) > 0)
        cb_puts(&buf, chunk, got);
    int fail = ferror(f) != 0;
    fclose(f);
    if (fail) {
        cb_free(&buf);
        return -1;
    }
    int rows = ucol_from_csv(col, buf.p, opts);
    cb_free(&buf);
    return rows;
}
