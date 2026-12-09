/*
 * utinydb_aggregate.cpp — upsert / distinct / group_by / aliases.
 *
 * Feature parity with the Python reference (python/utinydb/collection.py:
 * upsert, distinct, group_by, search, truncate, to_list, from_list).
 */

#include "utinydb.hpp"

#include <cstdio>

namespace utinydb {

namespace {

const Value *field_val(const Doc &doc, const std::string &key)
{
    for (const auto &kv : doc.fields())
        if (kv.first == key) return &kv.second;
    return nullptr;
}

bool val_as_num(const Value &v, double *out)
{
    if (const auto *i = std::get_if<int64_t>(&v)) {
        *out = static_cast<double>(*i);
        return true;
    }
    if (const auto *d = std::get_if<double>(&v)) {
        *out = *d;
        return true;
    }
    return false;                     /* bool is NOT a number here */
}

struct NumStats {
    int n = 0;
    bool all_int = true;
    double sum = 0, min = 0, max = 0;
};

NumStats group_stats(const std::vector<Doc *> &members,
                     const std::string &field)
{
    NumStats st;
    for (const Doc *d : members) {
        const Value *v = field_val(*d, field);
        double num;
        if (!v || !val_as_num(*v, &num)) continue;
        if (!std::holds_alternative<int64_t>(*v)) st.all_int = false;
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

void set_aggregate(Doc &row, const char *prefix, const std::string &field,
                   const NumStats &st, int kind /* 0 avg 1 sum 2 min 3 max */)
{
    const std::string key = std::string(prefix) + "_" + field;
    if (st.n == 0) {
        row.set_null(key);
        return;
    }
    if (kind == 0) {
        row.set_dbl(key, st.sum / static_cast<double>(st.n));
        return;
    }
    double v = kind == 1 ? st.sum : (kind == 2 ? st.min : st.max);
    if (st.all_int)
        row.set_int(key, static_cast<int64_t>(v));
    else
        row.set_dbl(key, v);
}

} /* anonymous namespace */

/* ------------------------------------------------------------ */

Doc *Collection::upsert(const Doc &query, const Doc &data)
{
    if (Doc *existing = find_one(query)) {
        int id = existing->id();
        update_by_id(id, data);       /* "_id" in data never applied */
        return get(id);
    }
    return &insert(data);
}

std::vector<Value> Collection::distinct(const std::string &field,
                                        const Doc *query) const
{
    std::vector<Value> out;
    for (const auto &dp : docs_) {
        if (query && !matches(*dp, *query)) continue;
        const Value *v = field_val(*dp, field);
        if (!v) continue;
        bool dup = false;
        for (const auto &seen : out)
            if (value_eq(seen, *v)) {
                dup = true;
                break;
            }
        if (!dup) out.push_back(*v);
    }
    return out;
}

std::vector<std::unique_ptr<Doc>> Collection::group_by(
        const std::string &field, const Doc *query) const
{
    return group_by(field, query, GroupOpts{});
}

std::vector<std::unique_ptr<Doc>> Collection::group_by(
        const std::string &field, const Doc *query,
        const GroupOpts &opts) const
{
    std::vector<std::unique_ptr<Doc>> rows;
    struct Group {
        Value key;
        std::vector<Doc *> members;
    };
    std::vector<Group> groups;

    for (const auto &dp : docs_) {
        if (query && !matches(*dp, *query)) continue;
        const Value *v = field_val(*dp, field);
        Value key = v ? *v : Value{nullptr};
        Group *g = nullptr;
        for (auto &candidate : groups)
            if (value_eq(candidate.key, key)) {
                g = &candidate;
                break;
            }
        if (!g) {
            groups.push_back(Group{std::move(key), {}});
            g = &groups.back();
        }
        g->members.push_back(dp.get());
    }

    for (auto &g : groups) {
        auto row = std::make_unique<Doc>();
        if (const auto *s = std::get_if<std::string>(&g.key))
            row->set_str(field, *s);
        else if (const auto *i = std::get_if<int64_t>(&g.key))
            row->set_int(field, *i);
        else if (const auto *d = std::get_if<double>(&g.key))
            row->set_dbl(field, *d);
        else if (const auto *b = std::get_if<bool>(&g.key))
            row->set_bool(field, *b);
        else
            row->set_null(field);

        if (opts.with_count)
            row->set_int("count",
                         static_cast<int64_t>(g.members.size()));
        if (opts.avg_field)
            set_aggregate(*row, "avg", *opts.avg_field,
                          group_stats(g.members, *opts.avg_field), 0);
        if (opts.sum_field)
            set_aggregate(*row, "sum", *opts.sum_field,
                          group_stats(g.members, *opts.sum_field), 1);
        if (opts.min_field)
            set_aggregate(*row, "min", *opts.min_field,
                          group_stats(g.members, *opts.min_field), 2);
        if (opts.max_field)
            set_aggregate(*row, "max", *opts.max_field,
                          group_stats(g.members, *opts.max_field), 3);
        rows.push_back(std::move(row));
    }
    return rows;
}

/* ------------------------------------------------------------ */
/* Aliases                                                       */
/* ------------------------------------------------------------ */

std::vector<Doc *> Collection::search(const Doc &query)
{
    return find(query);
}

int Collection::truncate()
{
    const bool had = !docs_.empty();
    clear();
    return had ? 1 : 0;
}

std::vector<Doc> Collection::to_list() const
{
    std::vector<Doc> out;
    out.reserve(docs_.size());
    for (const auto &dp : docs_)
        out.push_back(dp->clone());
    return out;
}

std::vector<int64_t> Collection::from_list(const std::vector<Doc> &docs)
{
    return insert_many(docs);
}

} /* namespace utinydb */
