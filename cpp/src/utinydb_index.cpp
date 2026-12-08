/*
 * utinydb_index.cpp — in-memory index management
 * (python utinydb/index.py parity).
 *
 * Keys canonicalise values so int 5 and double 5.0 produce the same
 * key (python dict-key equality); a MISSING field is a distinct key
 * from null (python _MISSING sentinel). Unique violations throw
 * UniqueError (python UniqueError < ConstraintError).
 */
#include "utinydb.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace utinydb {

/* ------------------------------------------------------------ */
/* canonical keys                                               */
/* ------------------------------------------------------------ */

namespace {

void canon_value(std::string &out, const Value &v);

void canon_str(std::string &out, const std::string &s)
{
    char hdr[32];
    std::snprintf(hdr, sizeof(hdr), "S%zu:", s.size());
    out += hdr;
    out += s;
}

void canon_value(std::string &out, const Value &v)
{
    if (std::holds_alternative<std::nullptr_t>(v)) {
        out += 'N';
    } else if (std::holds_alternative<bool>(v)) {
        out += std::get<bool>(v) ? 'T' : 'F';
    } else if (std::holds_alternative<int64_t>(v)) {
        /* python: int/float keys unify — canonicalise as double */
        char tmp[40];
        std::snprintf(tmp, sizeof(tmp), "D%.17g",
                      static_cast<double>(std::get<int64_t>(v)));
        out += tmp;
    } else if (std::holds_alternative<double>(v)) {
        char tmp[40];
        std::snprintf(tmp, sizeof(tmp), "D%.17g", std::get<double>(v));
        out += tmp;
    } else if (std::holds_alternative<std::string>(v)) {
        canon_str(out, std::get<std::string>(v));
    } else if (std::holds_alternative<std::shared_ptr<Doc>>(v)) {
        out += 'O';
        const Doc &d = *std::get<std::shared_ptr<Doc>>(v);
        for (const auto &kv : d.fields()) {
            canon_str(out, kv.first);
            canon_value(out, kv.second);
        }
        out += 'o';
    } else if (std::holds_alternative<std::shared_ptr<ValueArray>>(v)) {
        out += 'A';
        for (const auto &item :
             std::get<std::shared_ptr<ValueArray>>(v)->items)
            canon_value(out, item);
        out += 'a';
    }
}

/* python _resolve: dot paths walk into OBJECTS only; a missing
 * path yields MISSING (distinct from null). Returns false = MISSING. */
bool resolve_value(const Doc &doc, const std::string &field,
                   const Value **out)
{
    const Doc *cur = &doc;
    size_t start = 0;
    for (;;) {
        size_t dot = field.find('.', start);
        std::string part = field.substr(
            start, dot == std::string::npos
                       ? std::string::npos : dot - start);
        const Value *v = nullptr;
        for (const auto &kv : cur->fields())
            if (kv.first == part) { v = &kv.second; break; }
        if (!v) return false;             /* MISSING */
        if (dot == std::string::npos) {
            *out = v;
            return true;
        }
        if (!std::holds_alternative<std::shared_ptr<Doc>>(*v))
            return false;
        cur = std::get<std::shared_ptr<Doc>>(*v).get();
        start = dot + 1;
    }
}

std::string key_of_fields(const std::vector<std::string> &fields,
                          const Doc &doc)
{
    std::string key;
    for (size_t i = 0; i < fields.size(); i++) {
        if (i) key += '\x1E';
        const Value *v = nullptr;
        if (resolve_value(doc, fields[i], &v))
            canon_value(key, *v);
        else
            key += 'M';                    /* MISSING sentinel */
    }
    return key;
}

std::string key_from_cond(const std::vector<std::string> &fields,
                          const Doc &cond)
{
    std::string key;
    for (size_t i = 0; i < fields.size(); i++) {
        if (i) key += '\x1E';
        const Value *v = nullptr;
        for (const auto &kv : cond.fields())
            if (kv.first == fields[i]) { v = &kv.second; break; }
        if (!v) return std::string();      /* caller: no answer  */
        canon_value(key, *v);
    }
    return key;
}

} /* anonymous namespace */

/* ------------------------------------------------------------ */
/* Collection::Index                                             */
/* ------------------------------------------------------------ */

std::string Collection::Index::key_of(const Doc &doc) const
{
    return key_of_fields(fields, doc);
}

std::string Collection::Index::key_from(const Doc &cond) const
{
    return key_from_cond(fields, cond);
}

Collection::IndexEntry *
Collection::Index::find_entry(const std::string &key)
{
    for (auto &e : entries)
        if (e.key == key) return &e;
    return nullptr;
}

void Collection::Index::add(Doc &doc)
{
    std::string key = key_of(doc);
    IndexEntry *e = find_entry(key);
    if (unique && e && !e->docs.empty())
        throw UniqueError(
            "Unique constraint failed on field '" + fields[0] +
            "': value already exists");
    if (!e) {
        entries.push_back(IndexEntry{std::string(), {}});
        e = &entries.back();
        e->key = std::move(key);
    }
    e->docs.push_back(&doc);
}

void Collection::Index::remove(Doc &doc)
{
    std::string key = key_of(doc);
    IndexEntry *e = find_entry(key);
    if (!e) return;
    auto &v = e->docs;
    for (size_t i = v.size(); i-- > 0;) {
        if (v[i] == &doc || v[i]->id() == doc.id()) {
            v[i] = v.back();
            v.pop_back();
        }
    }
    if (v.empty()) {
        /* keep insertion order: erase the entry */
        for (size_t i = 0; i < entries.size(); i++)
            if (&entries[i] == e) {
                entries.erase(entries.begin() + static_cast<long>(i));
                break;
            }
    }
}

void Collection::Index::clear()
{
    entries.clear();
}

void Collection::Index::rebuild(
    const std::vector<std::unique_ptr<Doc>> &docs)
{
    clear();
    for (const auto &d : docs) add(*d);   /* throws UniqueError */
}

/* ------------------------------------------------------------ */
/* Collection index plumbing                                     */
/* ------------------------------------------------------------ */

void Collection::indexes_before_insert_(Doc &doc)
{
    for (auto &ix : indexes_)
        if (ix->unique) ix->add(doc);     /* throws before storing */
}

void Collection::indexes_after_insert_(Doc &doc)
{
    for (auto &ix : indexes_)
        if (!ix->unique) ix->add(doc);
}

void Collection::indexes_remove_(Doc &doc)
{
    for (auto &ix : indexes_) ix->remove(doc);
}

void Collection::indexes_clear_()
{
    for (auto &ix : indexes_) ix->clear();
}

void Collection::indexes_rebuild_()
{
    for (auto &ix : indexes_) ix->rebuild(docs_);  /* throws */
}

void Collection::create_index(const std::vector<std::string> &fields)
{
    if (fields.empty())
        throw std::invalid_argument("index needs at least one field");
    /* re-create replaces in place (python dict overwrite) */
    for (size_t i = 0; i < indexes_.size(); i++) {
        if (indexes_[i]->fields == fields) {
            auto fresh = std::make_unique<Index>();
            fresh->fields = fields;
            fresh->unique = false;
            fresh->rebuild(docs_);        /* cannot fail: non-unique */
            indexes_[i] = std::move(fresh);
            return;
        }
    }
    auto ix = std::make_unique<Index>();
    ix->fields = fields;
    ix->rebuild(docs_);
    indexes_.push_back(std::move(ix));
}

void Collection::create_unique_index(
    const std::vector<std::string> &fields)
{
    if (fields.empty())
        throw std::invalid_argument("index needs at least one field");
    auto fresh = std::make_unique<Index>();
    fresh->fields = fields;
    fresh->unique = true;
    fresh->rebuild(docs_);                /* throws UniqueError —
                                             NOT stored (python)  */
    for (size_t i = 0; i < indexes_.size(); i++) {
        if (indexes_[i]->fields == fields) {
            indexes_[i] = std::move(fresh);
            return;
        }
    }
    indexes_.push_back(std::move(fresh));
}

void Collection::drop_index(const std::vector<std::string> &fields)
{
    for (size_t i = 0; i < indexes_.size(); i++)
        if (indexes_[i]->fields == fields) {
            indexes_.erase(indexes_.begin() + static_cast<long>(i));
            return;
        }
}

std::vector<Collection::IndexInfo> Collection::indexes() const
{
    std::vector<IndexInfo> out;
    out.reserve(indexes_.size());
    for (const auto &ix : indexes_)
        out.push_back(IndexInfo{ix->fields, ix->unique});
    return out;
}

/* ------------------------------------------------------------ */
/* find acceleration (python _find_raw)                          */
/* ------------------------------------------------------------ */

bool Collection::index_lookup_(const Doc &cond,
                               std::vector<Doc *> &out) const
{
    if (indexes_.empty() || cond.field_count() == 0) return false;

    /* 1) single-field index == the only condition key */
    if (cond.field_count() == 1) {
        const auto &cf = cond.fields().front();
        for (const auto &ix : indexes_) {
            if (ix->fields.size() != 1 || ix->fields[0] != cf.first)
                continue;
            std::string key = ix->key_from(cond);
            auto *e = const_cast<Index *>(ix.get())
                          ->find_entry(key);
            out.clear();
            if (e) out = e->docs;
            return true;                  /* caller re-filters */
        }
    }

    /* 2) composite: declared order == sorted cond keys, or the same
     *    field set in any order */
    std::vector<std::string> cond_keys;
    cond_keys.reserve(cond.fields().size());
    for (const auto &kv : cond.fields()) cond_keys.push_back(kv.first);
    std::vector<std::string> sorted = cond_keys;
    std::sort(sorted.begin(), sorted.end());
    std::string joined;
    for (size_t i = 0; i < sorted.size(); i++) {
        if (i) joined += ',';
        joined += sorted[i];
    }

    for (const auto &ix : indexes_) {
        if (ix->fields.size() < 2) continue;
        std::string decl;
        for (size_t j = 0; j < ix->fields.size(); j++) {
            if (j) decl += ',';
            decl += ix->fields[j];
        }
        bool exact = (decl == joined);
        bool same_set = false;
        if (!exact && ix->fields.size() == cond_keys.size()) {
            same_set = true;
            for (const auto &k : cond_keys) {
                bool found = false;
                for (const auto &f : ix->fields)
                    if (f == k) { found = true; break; }
                if (!found) { same_set = false; break; }
            }
        }
        if (exact || same_set) {
            std::string key = ix->key_from(cond);
            /* key_from returns "" when a condition key is missing
             * (a real key is never empty — every part emits >= 1
             * character) → no answer, full scan */
            if (key.empty()) return false;
            auto *e = const_cast<Index *>(ix.get())->find_entry(key);
            out.clear();
            if (e) out = e->docs;
            return true;
        }
    }
    return false;
}

std::vector<Doc *> Collection::find_indexed_(const Doc &query)
{
    std::vector<Doc *> candidates;
    if (!index_lookup_(query, candidates)) {
        return collect([&](const Doc &d) { return matches(d, query); });
    }
    std::vector<Doc *> results;
    for (Doc *d : candidates)
        if (matches(*d, query)) results.push_back(d);
    return results;
}

/* ------------------------------------------------------------ */
/* Database: _meta.indexes restore                               */
/* ------------------------------------------------------------ */

void Database::restore_indexes_()
{
    for (const auto &spec : pending_indexes_) {
        if (spec.fields.empty()) continue;
        Collection &col = collection(spec.collection);
        if (spec.unique)
            col.create_unique_index(spec.fields);  /* throws */
        else
            col.create_index(spec.fields);
    }
    pending_indexes_.clear();
}

} /* namespace utinydb */
