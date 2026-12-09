/*
 * utinydb_json.cpp — Minimal JSON parser/writer for UTinyDB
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

#include "utinydb.hpp"

#include <cstdlib>
#include <cstring>
#include <sstream>
#include <cstdio>

namespace utinydb {

/* ============================================================
 * JSON Parser
 * ============================================================ */

struct JParser {
    const char *src;
    int         pos;
    int         len;
};

static void jp_skip_ws(JParser& p)
{
    while (p.pos < p.len) {
        char c = p.src[p.pos];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r')
            p.pos++;
        else
            break;
    }
}

static char jp_peek(JParser& p)
{
    jp_skip_ws(p);
    if (p.pos >= p.len) return '\0';
    return p.src[p.pos];
}

static char jp_next(JParser& p)
{
    jp_skip_ws(p);
    if (p.pos >= p.len) return '\0';
    return p.src[p.pos++];
}

static bool jp_expect(JParser& p, char c)
{
    return jp_next(p) == c;
}

/* Parse a JSON string (between quotes) */
static bool jp_parse_string(JParser& p, std::string& out)
{
    jp_skip_ws(p);
    if (p.pos >= p.len || p.src[p.pos] != '"') return false;
    p.pos++; /* skip opening " */

    out.clear();
    while (p.pos < p.len && p.src[p.pos] != '"') {
        if (p.src[p.pos] == '\\') {
            p.pos++;
            if (p.pos >= p.len) return false;
            switch (p.src[p.pos]) {
                case '"':  out += '"'; break;
                case '\\': out += '\\'; break;
                case '/':  out += '/'; break;
                case 'n':  out += '\n'; break;
                case 'r':  out += '\r'; break;
                case 't':  out += '\t'; break;
                case 'b':  out += '\b'; break;
                case 'f':  out += '\f'; break;
                default:   out += p.src[p.pos]; break;
            }
        } else {
            out += p.src[p.pos];
        }
        p.pos++;
    }
    if (p.pos >= p.len) return false;
    p.pos++; /* skip closing " */
    return true;
}

/* Parse a JSON number */
static Value jp_parse_number(JParser& p)
{
    jp_skip_ws(p);
    int start = p.pos;
    bool is_float = false;

    if (p.pos < p.len && p.src[p.pos] == '-') p.pos++;
    while (p.pos < p.len && p.src[p.pos] >= '0' && p.src[p.pos] <= '9')
        p.pos++;
    if (p.pos < p.len && p.src[p.pos] == '.') {
        is_float = true;
        p.pos++;
        while (p.pos < p.len && p.src[p.pos] >= '0' && p.src[p.pos] <= '9')
            p.pos++;
    }
    if (p.pos < p.len && (p.src[p.pos] == 'e' || p.src[p.pos] == 'E')) {
        is_float = true;
        p.pos++;
        if (p.pos < p.len && (p.src[p.pos] == '+' || p.src[p.pos] == '-'))
            p.pos++;
        while (p.pos < p.len && p.src[p.pos] >= '0' && p.src[p.pos] <= '9')
            p.pos++;
    }

    std::string tmp(p.src + start, static_cast<size_t>(p.pos - start));
    if (is_float)
        return Value{std::strtod(tmp.c_str(), nullptr)};
    else
        return Value{static_cast<int64_t>(std::strtoll(tmp.c_str(), nullptr, 10))};
}

/* Parse a JSON value and set it on a doc */
static Value jp_parse_value(JParser &p);

static void jp_parse_value_into(JParser& p, Doc& doc, const std::string& key)
{
    char c = jp_peek(p);

    if (c == '"') {
        std::string s;
        if (jp_parse_string(p, s))
            doc.set_str(key, s);
    } else if (c == '-' || (c >= '0' && c <= '9')) {
        Value v = jp_parse_number(p);
        if (std::holds_alternative<int64_t>(v))
            doc.set_int(key, std::get<int64_t>(v));
        else
            doc.set_dbl(key, std::get<double>(v));
    } else if (c == 't') {
        p.pos += 4; /* true */
        doc.set_bool(key, true);
    } else if (c == 'f') {
        p.pos += 5; /* false */
        doc.set_bool(key, false);
    } else if (c == 'n') {
        p.pos += 4; /* null */
        doc.set_null(key);
    } else if (c == '{' || c == '[') {
        Value v = jp_parse_value(p);
        if (const auto *o = std::get_if<std::shared_ptr<Doc>>(&v)) {
            if (*o) doc.set_object(key, **o);
        } else if (const auto *a =
                       std::get_if<std::shared_ptr<ValueArray>>(&v)) {
            if (*a) doc.set_array(key, (*a)->items);
        } else {
            doc.set_null(key);
        }
    } else {
        /* unknown token: skip to the value boundary */
        while (p.pos < p.len) {
            char ch = p.src[p.pos];
            if (ch == ',' || ch == '}' || ch == ']') break;
            p.pos++;
        }
    }
}

static std::unique_ptr<Doc> jp_parse_object(JParser& p);

/* Parse any JSON value: scalar, object (shared Doc) or array. */
static Value jp_parse_value(JParser &p)
{
    char c = jp_peek(p);
    if (c == '\0') return nullptr;
    if (c == '"') {
        std::string s;
        if (jp_parse_string(p, s)) return s;
        return nullptr;
    }
    if (c == '-' || (c >= '0' && c <= '9')) return jp_parse_number(p);
    if (c == 't') { p.pos += 4; return true; }
    if (c == 'f') { p.pos += 5; return false; }
    if (c == 'n') { p.pos += 4; return nullptr; }
    if (c == '{') {
        std::unique_ptr<Doc> d = jp_parse_object(p);
        if (!d) return nullptr;
        return std::shared_ptr<Doc>(std::move(d));
    }
    if (c == '[') {
        p.pos++;                     /* '[' */
        auto vec = std::make_shared<ValueArray>();
        if (jp_peek(p) == ']') {
            p.pos++;
            return vec;
        }
        for (;;) {
            vec->items.push_back(jp_parse_value(p));
            char n = jp_peek(p);
            if (n == ',') {
                p.pos++;
                continue;
            }
            if (n == ']') p.pos++;
            break;
        }
        return vec;
    }
    return nullptr;
}

static std::unique_ptr<Doc> jp_parse_object(JParser& p)
{
    if (!jp_expect(p, '{')) return nullptr;
    auto doc = std::make_unique<Doc>();

    if (jp_peek(p) == '}') {
        p.pos++;
        return doc;
    }

    for (;;) {
        std::string key;
        if (!jp_parse_string(p, key)) break;
        if (!jp_expect(p, ':')) break;

        jp_parse_value_into(p, *doc, key);

        if (jp_peek(p) == ',')
            p.pos++;
        else
            break;
    }
    if (!jp_expect(p, '}')) return nullptr;   /* unterminated object */

    /* Set _id from document field */
    doc->sync_id_from_field();

    return doc;
}

/* Parse a JSON array of objects into a collection.
 * Enforces the _id policy: positive unique integers; documents missing an
 * _id are repaired (auto-assigned). Returns true on success. */
static bool jp_parse_array(JParser& p, Collection& col)
{
    if (!jp_expect(p, '[')) return false;

    if (jp_peek(p) == ']') {
        p.pos++;
        return true;
    }

    for (;;) {
        auto doc = jp_parse_object(p);
        if (!doc) return false;

        /* _id policy */
        if (doc->has("_id")) {
            if (doc->get_type("_id") != ValType::Int) return false;
            int64_t idv = doc->get_int("_id");
            if (idv < 1 || idv > 2147483647LL) return false;
            for (int i = 0; i < col.doc_count(); i++) {
                if (col.doc_at(i).id() == static_cast<int>(idv))
                    return false; /* duplicate _id (file edited by hand?) */
            }
            doc->sync_id_from_field();
        } else {
            /* repair: missing _id gets the next auto-increment value */
            doc->set_int("_id", static_cast<int64_t>(col.peek_next_id()));
            doc->sync_id_from_field();
        }

        /* Add directly (not via insert, to preserve _id) */
        col.add_doc_raw(std::move(doc));

        if (jp_peek(p) == ',')
            p.pos++;
        else
            break;
    }
    return jp_expect(p, ']');
}

/* Skip any JSON value (used for unknown _meta members). */
static void jp_skip_value(JParser& p)
{
    char c = jp_peek(p);
    if (c == '\"') {
        std::string tmp;
        jp_parse_string(p, tmp);
        return;
    }
    if (c == '{' || c == '[') {
        char open = c;
        char close = (c == '{') ? '}' : ']';
        int depth = 0;
        while (p.pos < p.len) {
            char ch = p.src[p.pos];
            if (ch == open) depth++;
            else if (ch == close) {
                depth--;
                p.pos++;
                if (depth == 0) return;
                continue;
            }
            p.pos++;
        }
        return;
    }
    /* primitives: number / true / false / null */
    while (p.pos < p.len) {
        char ch = p.src[p.pos];
        if (ch == ',' || ch == '}' || ch == ']' || ch == ' ' ||
            ch == '\t' || ch == '\n' || ch == '\r')
            break;
        p.pos++;
    }
}

/* One raw _meta.indexes entry (moved into Database::pending). */
struct RawMetaIdx {
    std::string collection;
    std::vector<std::string> fields;
    bool unique = false;
};

/* Parse _meta.indexes: {"users": [{"fields": [...], "unique": bool}]} */
static bool jp_parse_meta_indexes(JParser& p,
                                  std::vector<RawMetaIdx>& out)
{
    if (!jp_expect(p, '{')) return false;
    if (jp_peek(p) == '}') { p.pos++; return true; }
    for (;;) {
        std::string col;
        if (!jp_parse_string(p, col)) return false;
        if (!jp_expect(p, ':') || !jp_expect(p, '[')) return false;
        if (jp_peek(p) != ']') {
            for (;;) {
                if (!jp_expect(p, '{')) return false;
                RawMetaIdx spec;
                spec.collection = col;
                if (jp_peek(p) != '}') {
                    for (;;) {
                        std::string k;
                        if (!jp_parse_string(p, k)) return false;
                        if (!jp_expect(p, ':')) return false;
                        if (k == "fields") {
                            if (!jp_expect(p, '[')) return false;
                            if (jp_peek(p) != ']') {
                                for (;;) {
                                    std::string f;
                                    if (!jp_parse_string(p, f))
                                        return false;
                                    spec.fields.push_back(f);
                                    if (jp_peek(p) == ',') p.pos++;
                                    else break;
                                }
                            }
                            if (!jp_expect(p, ']')) return false;
                        } else if (k == "unique") {
                            char c = jp_peek(p);
                            if (c == 't') {
                                if (!jp_expect(p, 't') ||
                                    !jp_expect(p, 'r') ||
                                    !jp_expect(p, 'u') ||
                                    !jp_expect(p, 'e'))
                                    return false;
                                spec.unique = true;
                            } else if (c == 'f') {
                                if (!jp_expect(p, 'f') ||
                                    !jp_expect(p, 'a') ||
                                    !jp_expect(p, 'l') ||
                                    !jp_expect(p, 's') ||
                                    !jp_expect(p, 'e'))
                                    return false;
                                spec.unique = false;
                            } else return false;
                        } else {
                            jp_skip_value(p);
                        }
                        if (jp_peek(p) == ',') p.pos++;
                        else break;
                    }
                }
                if (!jp_expect(p, '}')) return false;
                if (!spec.fields.empty()) out.push_back(std::move(spec));
                if (jp_peek(p) == ',') p.pos++;
                else break;
            }
        }
        if (!jp_expect(p, ']')) return false;
        if (jp_peek(p) == ',') p.pos++;
        else break;
    }
    return jp_expect(p, '}');
}

/* Parse the _meta object: captures "version" (validated by the
 * caller against Database::max_supported_version()).
 * Collects _meta.indexes entries into `idx_out`. */
static bool jp_parse_meta(JParser& p, std::vector<RawMetaIdx>& idx_out,
                          int64_t& version_out)
{
    if (!jp_expect(p, '{')) return false;
    if (jp_peek(p) == '}') {
        p.pos++;
        return true;
    }
    version_out = 1;
    for (;;) {
        std::string key;
        if (!jp_parse_string(p, key)) return false;
        if (!jp_expect(p, ':')) return false;
        if (key == "version") {
            char c = jp_peek(p);
            if (c == '-' || (c >= '0' && c <= '9')) {
                /* parse integer literal directly */
                bool neg = false;
                if (c == '-') { neg = true; p.pos++; }
                int64_t v = 0;
                bool any = false;
                while (p.pos < p.len && p.src[p.pos] >= '0' && p.src[p.pos] <= '9') {
                    v = v * 10 + (p.src[p.pos] - '0');
                    p.pos++;
                    any = true;
                }
                if (!any) return false;
                version_out = neg ? -v : v;
            } else {
                return false;
            }
        } else if (key == "indexes") {
            if (!jp_parse_meta_indexes(p, idx_out)) return false;
        } else {
            jp_skip_value(p);
        }
        if (jp_peek(p) == ',')
            p.pos++;
        else
            break;
    }
    if (!jp_expect(p, '}')) return false;
    return true;
}

bool detail_json_parse(Database& db, const std::string& json)
{
    std::vector<RawMetaIdx> raw_idx;   /* _meta.indexes capture */
    JParser p;
    p.src = json.c_str();
    p.pos = 0;
    p.len = static_cast<int>(json.size());

    /* empty / whitespace-only input = empty database */
    while (p.pos < p.len) {
        char c = p.src[p.pos];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') p.pos++;
        else break;
    }
    if (p.pos >= p.len) return true;

    if (!jp_expect(p, '{')) return false;

    if (jp_peek(p) == '}') {
        p.pos++;
        return true;
    }

    for (;;) {
        char c = jp_peek(p);
        if (c == '}') break;
        if (c != '"') return false;
        std::string col_name;
        if (!jp_parse_string(p, col_name)) return false;
        if (!jp_expect(p, ':')) return false;

        if (col_name == "_meta") {
            int64_t meta_version = 1;
        if (!jp_parse_meta(p, raw_idx, meta_version))
            return false;
        if (meta_version < 1
                || meta_version > Database::max_supported_version())
            return false;
        db.version_ = static_cast<int>(meta_version);
        } else {
            /* validate BEFORE db.collection() (which throws) so a bad
             * name fails the parse as a normal parse error (item:
             * validation des noms de collection) */
            if (!valid_collection_name(col_name)) return false;
            Collection& col = db.collection(col_name);
            if (!jp_parse_array(p, col)) return false;
        }

        if (jp_peek(p) == ',')
            p.pos++;
        else
            break;
    }

    if (!jp_expect(p, '}')) return false;
    /* refuse trailing garbage */
    while (p.pos < p.len) {
        char c = p.src[p.pos];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') p.pos++;
        else return false;
    }
    /* eager index restore (python Collection._restore_indexes) —
     * a unique violation throws UniqueError out of the open */
    for (auto &spec : raw_idx) {
        db.pending_indexes_.push_back(Database::MetaIndexSpec{
            std::move(spec.collection), std::move(spec.fields),
            spec.unique});
    }
    db.restore_indexes_();
    return true;
}

/* ============================================================
 * JSON Writer
 * ============================================================ */

static void jb_indent(std::string& buf, int level, bool pretty)
{
    if (!pretty) return;
    buf.append(static_cast<size_t>(level * 2), ' ');
}

static void jb_nl(std::string& buf, bool pretty)
{
    if (pretty) buf += '\n';
}

static void jb_write_string(std::string& buf, const std::string& s)
{
    buf += '"';
    for (char c : s) {
        switch (c) {
            case '"':  buf += "\\\""; break;
            case '\\': buf += "\\\\"; break;
            case '\n': buf += "\\n"; break;
            case '\r': buf += "\\r"; break;
            case '\t': buf += "\\t"; break;
            case '\b': buf += "\\b"; break;
            case '\f': buf += "\\f"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) {
                    char esc[8];
                    std::snprintf(esc, sizeof(esc), "\\u%04x",
                                  static_cast<unsigned char>(c));
                    buf += esc;
                } else {
                    buf += c;
                }
        }
    }
    buf += '"';
}

static void jb_write_doc(std::string& buf, const Doc& doc,
                         int indent, bool pretty);

static void jb_write_value(std::string& buf, const Value& v,
                           int indent = 0, bool pretty = false)
{
    if (std::holds_alternative<std::nullptr_t>(v)) {
        buf += "null";
    } else if (std::holds_alternative<bool>(v)) {
        buf += std::get<bool>(v) ? "true" : "false";
    } else if (std::holds_alternative<int64_t>(v)) {
        buf += std::to_string(std::get<int64_t>(v));
    } else if (std::holds_alternative<double>(v)) {
        char num[64];
        std::snprintf(num, sizeof(num), "%.17g", std::get<double>(v));
        buf += num;
    } else if (std::holds_alternative<std::string>(v)) {
        jb_write_string(buf, std::get<std::string>(v));
    } else if (const auto *obj =
                   std::get_if<std::shared_ptr<Doc>>(&v)) {
        if (*obj) jb_write_doc(buf, **obj, indent, pretty);
        else buf += "null";
    } else if (const auto *arr =
                   std::get_if<std::shared_ptr<ValueArray>>(&v)) {
        if (!arr || !*arr) {
            buf += "null";
            return;
        }
        buf += '[';
        bool first = true;
        for (const auto &e : (*arr)->items) {
            if (!first) buf += ',';
            if (pretty) {
                buf += '\n';
                for (int i = 0; i < indent + 1; i++) buf += "  ";
            }
            jb_write_value(buf, e, indent + 1, pretty);
            first = false;
        }
        if (pretty) {
            buf += '\n';
            for (int i = 0; i < indent; i++) buf += "  ";
        }
        buf += ']';
    }
}

std::string detail_json_value(const Value &v)
{
    std::string buf;
    jb_write_value(buf, v, 0, false);
    return buf;
}

static void jb_write_doc(std::string& buf, const Doc& doc,
                          int indent, bool pretty)
{
    buf += '{';
    jb_nl(buf, pretty);

    bool first = true;
    for (const auto& [key, val] : doc.fields()) {
        if (!first) {
            buf += ',';
            jb_nl(buf, pretty);
        }
        jb_indent(buf, indent + 1, pretty);
        jb_write_string(buf, key);
        buf += pretty ? ": " : ":";
        jb_write_value(buf, val, indent + 1, pretty);
        first = false;
    }

    jb_nl(buf, pretty);
    jb_indent(buf, indent, pretty);
    buf += '}';
}

std::string detail_json_write(const Database& db, bool pretty)
{
    std::string buf;
    buf.reserve(1024);

    buf += '{';
    jb_nl(buf, pretty);

    /* _meta — format version (always written first) */
    jb_indent(buf, 1, pretty);
    buf += "\"_meta\": {";
    jb_nl(buf, pretty);
    jb_indent(buf, 2, pretty);
    buf += "\"version\": " + std::to_string(db.version()) + ",";
    jb_nl(buf, pretty);
    /* _meta.indexes — live registry (python DEFAULT_META shape) */
    jb_indent(buf, 2, pretty);
    buf += "\"indexes\": {";
    {
        bool first = true;
        for (int c = 0; c < db.collection_count(); c++) {
            const auto& col = db.collection_at(c);
            auto infos = col.indexes();
            if (infos.empty()) continue;
            if (!first) buf += ',';
            first = false;
            jb_nl(buf, pretty);
            jb_indent(buf, 3, pretty);
            jb_write_string(buf, col.name());
            buf += ": [";
            for (size_t i = 0; i < infos.size(); i++) {
                if (i) buf += ", ";
                buf += "{\"fields\": [";
                for (size_t j = 0; j < infos[i].fields.size(); j++) {
                    if (j) buf += ", ";
                    jb_write_string(buf, infos[i].fields[j]);
                }
                buf += "], \"unique\": ";
                buf += infos[i].unique ? "true" : "false";
                buf += "}";
            }
            buf += "]";
        }
        if (!first) {
            jb_nl(buf, pretty);
            jb_indent(buf, 2, pretty);
        }
    }
    buf += '}';
    jb_nl(buf, pretty);
    jb_indent(buf, 1, pretty);
    buf += '}';

    for (int c = 0; c < db.collection_count(); c++) {
        const auto& col = db.collection_at(c);
        buf += ',';
        jb_nl(buf, pretty);
        jb_indent(buf, 1, pretty);
        jb_write_string(buf, col.name());
        buf += pretty ? ": [" : ":[";
        jb_nl(buf, pretty);

        for (int d = 0; d < col.doc_count(); d++) {
            if (d > 0) {
                buf += ',';
                jb_nl(buf, pretty);
            }
            jb_indent(buf, 2, pretty);
            jb_write_doc(buf, col.doc_at(d), 2, pretty);
        }

        jb_nl(buf, pretty);
        jb_indent(buf, 1, pretty);
        buf += ']';
    }

    jb_nl(buf, pretty);
    buf += '}';
    jb_nl(buf, pretty);

    return buf;
}

/* ============================================================
 * Single-document helpers (JSONL)
 * ============================================================ */

std::unique_ptr<Doc> detail_json_parse_doc(const std::string& s)
{
    JParser p;
    p.src = s.c_str();
    p.pos = 0;
    p.len = static_cast<int>(s.size());
    jp_skip_ws(p);
    if (p.pos >= p.len) return nullptr;
    auto doc = jp_parse_object(p);
    if (!doc) return nullptr;
    jp_skip_ws(p);
    if (p.pos != p.len) return nullptr;      /* trailing garbage */
    return doc;
}

std::string detail_json_write_doc(const Doc& d)
{
    std::string buf;
    jb_write_doc(buf, d, 0, false);
    return buf;
}

} /* namespace utinydb */
