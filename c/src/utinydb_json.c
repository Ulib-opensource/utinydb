/*
 * utinydb_json.c — Minimal JSON parser/writer for UTinyDB
 *
 * Parses and writes the format:
 * {
 *   "collection_name": [
 *     {"_id": 1, "key": "value", "num": 42, ...},
 *     ...
 *   ],
 *   ...
 * }
 */

#include "utinydb.h"

/* ============================================================
 * JSON Parser
 * ============================================================ */

typedef struct {
    const char *src;
    int         pos;
    int         len;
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

static char jp_next(JParser *p)
{
    jp_skip_ws(p);
    if (p->pos >= p->len) return '\0';
    return p->src[p->pos++];
}

static int jp_expect(JParser *p, char c)
{
    if (jp_next(p) != c) return 0;
    return 1;
}

/* Parse a JSON string (between quotes). Returns malloc'd string. */
static char *jp_parse_string(JParser *p)
{
    jp_skip_ws(p);
    if (p->pos >= p->len || p->src[p->pos] != '"') return NULL;
    p->pos++; /* skip opening " */

    /* Calculate size first */
    int start = p->pos;
    size_t len = 0;
    while (p->pos < p->len && p->src[p->pos] != '"') {
        if (p->src[p->pos] == '\\') {
            p->pos++;
            if (p->pos >= p->len) return NULL;
        }
        p->pos++;
        len++;
    }
    if (p->pos >= p->len) return NULL;
    p->pos++; /* skip closing " */

    /* Build string */
    char *buf = (char *)malloc(len + 1);
    if (!buf) return NULL;
    int src_i = start;
    size_t dst_i = 0;
    while (dst_i < len) {
        if (p->src[src_i] == '\\') {
            src_i++;
            switch (p->src[src_i]) {
                case '"':  buf[dst_i] = '"'; break;
                case '\\': buf[dst_i] = '\\'; break;
                case '/':  buf[dst_i] = '/'; break;
                case 'n':  buf[dst_i] = '\n'; break;
                case 'r':  buf[dst_i] = '\r'; break;
                case 't':  buf[dst_i] = '\t'; break;
                case 'b':  buf[dst_i] = '\b'; break;
                case 'f':  buf[dst_i] = '\f'; break;
                default:   buf[dst_i] = p->src[src_i]; break;
            }
        } else {
            buf[dst_i] = p->src[src_i];
        }
        src_i++;
        dst_i++;
    }
    buf[dst_i] = '\0';
    return buf;
}

/* Parse a JSON number into a UVal */
static UVal jp_parse_number(JParser *p)
{
    UVal v;
    v.type = UTDB_INT;
    v.int_val = 0;

    jp_skip_ws(p);
    int start = p->pos;
    int is_float = 0;
    if (p->pos < p->len && p->src[p->pos] == '-') p->pos++;
    while (p->pos < p->len && p->src[p->pos] >= '0' && p->src[p->pos] <= '9')
        p->pos++;
    if (p->pos < p->len && p->src[p->pos] == '.') {
        is_float = 1;
        p->pos++;
        while (p->pos < p->len && p->src[p->pos] >= '0' && p->src[p->pos] <= '9')
            p->pos++;
    }
    if (p->pos < p->len && (p->src[p->pos] == 'e' || p->src[p->pos] == 'E')) {
        is_float = 1;
        p->pos++;
        if (p->pos < p->len && (p->src[p->pos] == '+' || p->src[p->pos] == '-'))
            p->pos++;
        while (p->pos < p->len && p->src[p->pos] >= '0' && p->src[p->pos] <= '9')
            p->pos++;
    }

    /* Extract substring */
    int len = p->pos - start;
    char tmp[64];
    if (len >= 63) len = 63;
    memcpy(tmp, p->src + start, (size_t)len);
    tmp[len] = '\0';

    if (is_float) {
        v.type = UTDB_DOUBLE;
        v.dbl_val = strtod(tmp, NULL);
    } else {
        v.type = UTDB_INT;
        v.int_val = strtoll(tmp, NULL, 10);
    }
    return v;
}

/* Forward declaration */
static void jp_parse_value_into(JParser *p, UDoc *doc, const char *key);

/* Parse a JSON value and set it on the doc */
static void jp_parse_value_into(JParser *p, UDoc *doc, const char *key)
{
    char c = jp_peek(p);

    if (c == '"') {
        char *s = jp_parse_string(p);
        if (s) {
            udoc_set_str(doc, key, s);
            free(s);
        }
    } else if (c == '-' || (c >= '0' && c <= '9')) {
        UVal v = jp_parse_number(p);
        if (v.type == UTDB_INT)
            udoc_set_int(doc, key, v.int_val);
        else
            udoc_set_dbl(doc, key, v.dbl_val);
    } else if (c == 't') {
        /* true */
        p->pos += 4;
        udoc_set_bool(doc, key, 1);
    } else if (c == 'f') {
        /* false */
        p->pos += 5;
        udoc_set_bool(doc, key, 0);
    } else if (c == 'n') {
        /* null */
        p->pos += 4;
        udoc_set_null(doc, key);
    } else {
        /* Skip unknown (arrays, nested objects — not supported in flat docs) */
        /* For now, skip until comma/bracket/brace */
        int depth = 0;
        while (p->pos < p->len) {
            char ch = p->src[p->pos];
            if (ch == '{' || ch == '[') depth++;
            else if (ch == '}' || ch == ']') {
                if (depth == 0) break;
                depth--;
            }
            else if ((ch == ',' || ch == '}') && depth == 0) break;
            p->pos++;
        }
    }
}

/* Parse a JSON object into a UDoc */
static UDoc *jp_parse_object(JParser *p)
{
    if (!jp_expect(p, '{')) return NULL;
    UDoc *doc = udoc_new();

    if (jp_peek(p) == '}') {
        p->pos++;
        return doc;
    }

    for (;;) {
        char *key = jp_parse_string(p);
        if (!key) break;
        if (!jp_expect(p, ':')) { free(key); break; }

        jp_parse_value_into(p, doc, key);
        free(key);

        if (jp_peek(p) == ',') {
            p->pos++;
        } else {
            break;
        }
    }
    jp_expect(p, '}');

    /* Set _id from document field */
    if (udoc_has(doc, "_id")) {
        doc->_id = (int)udoc_get_int(doc, "_id");
    }
    return doc;
}

/* Parse a JSON array of objects into a collection */
static void jp_parse_array(JParser *p, UCollection *col)
{
    if (!jp_expect(p, '[')) return;

    if (jp_peek(p) == ']') {
        p->pos++;
        return;
    }

    for (;;) {
        UDoc *doc = jp_parse_object(p);
        if (!doc) break;

        /* Add directly (not via ucol_insert to preserve _id) */
        if (col->count >= col->capacity) {
            col->capacity *= 2;
            col->docs = (UDoc **)realloc(col->docs,
                                          sizeof(UDoc *) * (size_t)col->capacity);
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
    jp_expect(p, ']');
}

int utinydb__json_parse(UTinyDB *db, const char *json)
{
    if (!db || !json) return 0;
    JParser p;
    p.src = json;
    p.pos = 0;
    p.len = (int)strlen(json);

    if (!jp_expect(&p, '{')) return 0;

    if (jp_peek(&p) == '}') {
        p.pos++;
        return 1;
    }

    for (;;) {
        char *col_name = jp_parse_string(&p);
        if (!col_name) break;
        if (!jp_expect(&p, ':')) { free(col_name); break; }

        UCollection *col = utinydb_collection(db, col_name);
        jp_parse_array(&p, col);
        free(col_name);

        if (jp_peek(&p) == ',') {
            p.pos++;
        } else {
            break;
        }
    }
    jp_expect(&p, '}');
    return 1;
}

/* ============================================================
 * JSON Writer
 * ============================================================ */

/* Dynamic string buffer */
typedef struct {
    char  *buf;
    int    len;
    int    cap;
} JBuf;

static JBuf jb_new(void)
{
    JBuf b;
    b.cap = 1024;
    b.buf = (char *)malloc((size_t)b.cap);
    b.buf[0] = '\0';
    b.len = 0;
    return b;
}

static void jb_ensure(JBuf *b, int extra)
{
    while (b->len + extra + 1 > b->cap) {
        b->cap *= 2;
        b->buf = (char *)realloc(b->buf, (size_t)b->cap);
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

static void jb_write_value(JBuf *b, const UVal *v)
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
    }
}

static void jb_write_doc(JBuf *b, const UDoc *doc, int indent, int pretty)
{
    jb_append_char(b, '{');
    jb_nl(b, pretty);

    int first = 1;
    for (int i = 0; i < doc->count; i++) {
        UField *f = &doc->fields[i];
        if (!first) {
            jb_append_char(b, ',');
            jb_nl(b, pretty);
        }
        jb_indent(b, indent + 1, pretty);
        jb_write_string(b, f->key);
        jb_append(b, pretty ? ": " : ":");
        jb_write_value(b, &f->value);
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

    for (int c = 0; c < db->col_count; c++) {
        UCollection *col = db->collections[c];
        if (c > 0) {
            jb_append_char(&b, ',');
            jb_nl(&b, pretty);
        }
        jb_indent(&b, 1, pretty);
        jb_write_string(&b, col->name);
        jb_append(&b, pretty ? ": [" : ":[");
        jb_nl(&b, pretty);

        for (int d = 0; d < col->count; d++) {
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
