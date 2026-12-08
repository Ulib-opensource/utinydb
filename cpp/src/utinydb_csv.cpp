/*
 * utinydb_csv.cpp — RFC 4180 CSV import/export (utdb-csv spec v1).
 *
 * Writing: UTF-8, CRLF endings (final CRLF included), optional header,
 * minimal quoting, columns = union of fields with _id first.
 * Reading: CR/LF/CRLF, BOM ignored, blank lines skipped, last record
 * without terminator accepted, quoted cells preserved verbatim.
 * Import is atomic: parse everything first, mutate the collection only
 * after the whole text validated.
 */

#include "utinydb.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <optional>
#include <sstream>

namespace utinydb {

namespace {

/* ------------------------------------------------------------
 * Number grammar / scalar lookalikes
 * ------------------------------------------------------------ */

/* JSON-style number scan: -?(0|[1-9][0-9]*)(.\d+)?([eE][+-]?\d+)?
 * 0 = not a number, 1 = integer, 2 = float (fraction/exponent). */
int scan_number(std::string_view s)
{
    size_t i = 0;
    const size_t n = s.size();
    if (i < n && s[i] == '-') i++;
    if (i >= n) return 0;
    if (s[i] == '0') {
        i++;
        if (i < n && std::isdigit(static_cast<unsigned char>(s[i]))) return 0;
    } else if (s[i] >= '1' && s[i] <= '9') {
        while (i < n && std::isdigit(static_cast<unsigned char>(s[i]))) i++;
    } else {
        return 0;
    }
    bool is_float = false;
    if (i < n && s[i] == '.') {
        i++;
        if (i >= n || !std::isdigit(static_cast<unsigned char>(s[i]))) return 0;
        while (i < n && std::isdigit(static_cast<unsigned char>(s[i]))) i++;
        is_float = true;
    }
    if (i < n && (s[i] == 'e' || s[i] == 'E')) {
        i++;
        if (i < n && (s[i] == '+' || s[i] == '-')) i++;
        if (i >= n || !std::isdigit(static_cast<unsigned char>(s[i]))) return 0;
        while (i < n && std::isdigit(static_cast<unsigned char>(s[i]))) i++;
        is_float = true;
    }
    if (i != n) return 0;
    return is_float ? 2 : 1;
}

/* Would an UNQUOTED cell with this text fail to stay a string? */
bool looks_scalar(std::string_view s)
{
    if (s.empty()) return true;
    if (s == "true" || s == "True" || s == "false" || s == "False")
        return true;
    if (scan_number(s) != 0) return true;
    return s[0] == '{' || s[0] == '[' || s[0] == '\'';
}

/* Shortest %.15g that round-trips, falling back to %.17g; keep a
 * fraction or exponent so the text re-parses as a float. */
std::string format_double(double d)
{
    char num[64];
    std::snprintf(num, sizeof num, "%.15g", d);
    if (std::strtod(num, nullptr) != d)
        std::snprintf(num, sizeof num, "%.17g", d);
    std::string out(num);
    if (out.find_first_of(".eE") == std::string::npos) out += ".0";
    return out;
}

/* ------------------------------------------------------------
 * Cell formatting (export)
 * ------------------------------------------------------------ */

char delimiter_of(const CsvOptions& o)
{
    return o.delimiter.empty() ? ',' : o.delimiter[0];
}

bool has_byte(const std::string& s, char c)
{
    return s.find(c) != std::string::npos;
}

/* One string value as a (possibly quoted) CSV cell. */
void put_string(std::string& out, std::string s, char d, bool escape)
{
    if (escape && !s.empty() &&
        (s[0] == '=' || s[0] == '+' || s[0] == '-' || s[0] == '@' ||
         s[0] == '\t' || s[0] == '\r' || s[0] == '\n'))
        s.insert(s.begin(), '\'');           /* OWASP ASVS V1.2.10 */
    bool quote = has_byte(s, d) || has_byte(s, '"') || has_byte(s, '\n') ||
                 has_byte(s, '\r') || looks_scalar(s);
    if (!quote) {
        out += s;
        return;
    }
    out += '"';
    for (char c : s) {
        if (c == '"') out += '"';
        out += c;
    }
    out += '"';
}

void put_value(std::string& out, const Value *v, char d, bool escape)
{
    if (!v) return;                           /* missing cell -> empty */
    if (std::holds_alternative<std::nullptr_t>(*v)) return;   /* null  */
    if (const auto *b = std::get_if<bool>(v)) {
        out += *b ? "true" : "false";
    } else if (const auto *i = std::get_if<int64_t>(v)) {
        out += std::to_string(*i);
    } else if (const auto *f = std::get_if<double>(v)) {
        if (std::isfinite(*f)) out += format_double(*f);
                                          /* non-finite -> empty cell */
    } else if (std::holds_alternative<std::shared_ptr<Doc>>(*v) ||
               std::holds_alternative<std::shared_ptr<ValueArray>>(
                   *v)) {
        /* nested value: JSON cell, quoted like any string */
        put_string(out, detail_json_value(*v), d, escape);
    } else if (const auto *s = std::get_if<std::string>(v)) {
        put_string(out, *s, d, escape);
    }
}

/* ------------------------------------------------------------
 * Parser — records of (value, was_quoted) cells
 * ------------------------------------------------------------ */

struct Cell {
    std::string val;
    bool quoted = false;
};
using Record = std::vector<Cell>;

/* Returns false on an unterminated quoted field. */
bool parse_records(const std::string& text, char d, std::vector<Record>& out)
{
    out.clear();
    size_t i = 0;
    size_t n = text.size();
    if (n >= 3 && static_cast<unsigned char>(text[0]) == 0xef &&
        static_cast<unsigned char>(text[1]) == 0xbb &&
        static_cast<unsigned char>(text[2]) == 0xbf)
        i = 3;
    while (i < n) {
        char c = text[i];
        if (c == '\r' || c == '\n') {         /* blank line: skip */
            if (c == '\r') {
                i++;
                if (i < n && text[i] == '\n') i++;
            } else {
                i++;
            }
            continue;
        }
        out.emplace_back();
        Record& rec = out.back();
        for (;;) {
            if (i < n && text[i] == '"') {
                i++;
                std::string buf;
                bool closed = false;
                while (i < n) {
                    if (text[i] == '"') {
                        if (i + 1 < n && text[i + 1] == '"') {
                            buf += '"';
                            i += 2;
                            continue;
                        }
                        i++;
                        closed = true;
                        break;
                    }
                    buf += text[i];
                    i++;
                }
                if (!closed) return false;    /* unterminated quote */
                /* lenient: swallow stray chars after the closing quote */
                while (i < n && text[i] != d && text[i] != '\r' &&
                       text[i] != '\n')
                    i++;
                rec.push_back({std::move(buf), true});
            } else {
                size_t start = i;
                while (i < n && text[i] != d && text[i] != '\r' &&
                       text[i] != '\n')
                    i++;
                rec.push_back({text.substr(start, i - start), false});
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
    return true;
}

/* ------------------------------------------------------------
 * Cell -> value (inference)
 * ------------------------------------------------------------ */

void set_cell(Doc& doc, const std::string& key, const std::string& val,
              bool quoted, bool infer)
{
    if (quoted) {                             /* quoted -> always string */
        doc.set_str(key, val);
        return;
    }
    if (val.empty()) {                        /* unquoted empty -> null  */
        doc.set_null(key);
        return;
    }
    if (!infer) {
        doc.set_str(key, val);
        return;
    }
    if (val == "true" || val == "True") {
        doc.set_bool(key, true);
        return;
    }
    if (val == "false" || val == "False") {
        doc.set_bool(key, false);
        return;
    }
    int kind = scan_number(val);
    if (kind == 1) {
        errno = 0;
        char *end = nullptr;
        long long v = std::strtoll(val.c_str(), &end, 10);
        if (errno != ERANGE && end && *end == '\0') {
            doc.set_int(key, static_cast<int64_t>(v));
            return;
        }
    } else if (kind == 2) {
        char *end = nullptr;
        double v = std::strtod(val.c_str(), &end);
        if (end && *end == '\0' && std::isfinite(v)) {
            doc.set_dbl(key, v);
            return;
        }
    }
    doc.set_str(key, val);
}

const Value *find_field(const Doc& doc, const std::string& key)
{
    for (const auto& kv : doc.fields())
        if (kv.first == key) return &kv.second;
    return nullptr;
}

} /* anonymous namespace */

/* ------------------------------------------------------------
 * Export
 * ------------------------------------------------------------ */

std::string Collection::to_csv(const CsvOptions& opts) const
{
    const char d = delimiter_of(opts);
    std::string out;
    if (opts.bom) out += "\xef\xbb\xbf";

    /* columns: union of fields in first-appearance order, _id first */
    std::vector<std::string> cols;
    if (!docs_.empty()) {
        cols.emplace_back("_id");
        for (const auto& doc : docs_)
            for (const auto& kv : doc->fields())
                if (kv.first != "_id" &&
                    std::find(cols.begin(), cols.end(), kv.first) == cols.end())
                    cols.push_back(kv.first);
    }

    if (opts.header && !cols.empty()) {
        for (size_t i = 0; i < cols.size(); i++) {
            if (i) out += d;
            put_string(out, cols[i], d, false);
        }
        out += "\r\n";
    }
    for (const auto& doc : docs_) {
        for (size_t i = 0; i < cols.size(); i++) {
            if (i) out += d;
            if (cols[i] == "_id") {
                out += std::to_string(doc->id());
            } else {
                put_value(out, find_field(*doc, cols[i]), d,
                          opts.escape_formulas);
            }
        }
        out += "\r\n";
    }
    return out;
}

bool Collection::export_csv(const std::string& path,
                            const CsvOptions& opts) const
{
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    const std::string text = to_csv(opts);
    f.write(text.data(), static_cast<std::streamsize>(text.size()));
    return f.good();
}

/* ------------------------------------------------------------
 * Import (atomic)
 * ------------------------------------------------------------ */

int Collection::from_csv(const std::string& text, const CsvOptions& opts)
{
    const char d = delimiter_of(opts);
    std::vector<Record> recs;
    if (!parse_records(text, d, recs)) return -1;
    if (recs.empty()) return 0;               /* empty file: nothing to do */
    if (!opts.header) return -1;              /* header row required       */

    /* --- header --- */
    std::vector<std::string> cols;
    for (const Cell& c : recs[0]) {
        if (c.val.empty()) return -1;         /* empty column name        */
        if (std::find(cols.begin(), cols.end(), c.val) != cols.end())
            return -1;                        /* duplicate column name    */
        cols.push_back(c.val);
    }

    /* --- build all documents (no mutation yet) --- */
    struct Parsed {
        Doc doc;
        std::optional<int64_t> pending_id;
    };
    std::vector<Parsed> parsed;
    parsed.reserve(recs.size() - 1);
    for (size_t r = 1; r < recs.size(); r++) {
        const Record& cells = recs[r];
        if (cells.size() > cols.size()) return -1;  /* too many cells */
        Parsed p;
        for (size_t i = 0; i < cols.size(); i++) {
            if (i < cells.size())
                set_cell(p.doc, cols[i], cells[i].val, cells[i].quoted,
                         opts.infer_types);
            else
                p.doc.set_null(cols[i]);            /* short row -> null */
        }
        if (auto id = p.doc.try_get_int("_id")) p.pending_id = *id;
        parsed.push_back(std::move(p));
    }

    /* --- apply: ids first, then insert (one auto_save at the end) --- */
    std::vector<int> used;
    used.reserve(parsed.size());
    auto taken = [this, &used](int id) {
        if (std::find(used.begin(), used.end(), id) != used.end())
            return true;
        for (const auto& d : docs_)
            if (d->id() == id) return true;
        return false;
    };
    for (auto& p : parsed) {
        std::optional<int> keep;
        if (p.pending_id && *p.pending_id >= 1 &&
            *p.pending_id <= static_cast<int64_t>(INT32_MAX)) {
            int id = static_cast<int>(*p.pending_id);
            if (!taken(id)) keep = id;
        }
        int id;
        if (keep) {
            id = *keep;
            p.doc.id_ = id;                   /* Collection is a friend  */
            p.doc.set_value("_id", static_cast<int64_t>(id));
            if (id >= next_id_) next_id_ = id + 1;
        } else {
            p.doc.remove_field("_id");        /* invalid/dup -> auto id  */
            id = next_id_++;
            p.doc.id_ = id;
            p.doc.set_value("_id", static_cast<int64_t>(id));
        }
        used.push_back(id);
        docs_.push_back(std::make_unique<Doc>(std::move(p.doc)));
    }
    if (!parsed.empty() && db_) db_->invalidate_cache(name_);
    auto_save();
    return static_cast<int>(parsed.size());
}

int Collection::import_csv(const std::string& path, const CsvOptions& opts)
{
    std::ifstream f(path, std::ios::binary);
    if (!f) return -1;
    std::ostringstream ss;
    ss << f.rdbuf();
    if (f.bad()) return -1;
    return from_csv(ss.str(), opts);
}

} /* namespace utinydb */
