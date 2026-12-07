/*
 * bench.cpp — UTinyDB micro-benchmark
 *
 * Measures: insert, insert_many, find x10, save, reload.
 * Uses std::chrono only — no external dependency.
 *
 * Run:  make bench        (from cpp/)
 *       ./build/bench
 */

#include "utinydb.hpp"

#include <chrono>
#include <cstdio>
#include <string>
#include <vector>

using namespace utinydb;

static long long now_us()
{
    return std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

static void row(const char *label, long long total_us, int n, const char *unit)
{
    double per = n > 0 ? static_cast<double>(total_us) / n : 0.0;
    std::printf("  %-28s %10lld us   %12.0f %s/s\n",
                label, total_us, per > 0 ? 1e6 / per : 0.0, unit);
}

int main()
{
    const int N = 10000;
    std::printf("UTinyDB (C++) micro-benchmark — %d docs\n", N);
    std::printf("==================================================\n");

    auto db = Database::memory();
    auto& bench = db->collection("bench");

    /* --- single insert (1k, per TDL) --- */
    {
        auto& small = db->collection("small");
        auto t0 = now_us();
        for (int i = 0; i < 1000; i++) {
            Doc d;
            d.set_int("i", i);
            small.insert(d);
        }
        auto t1 = now_us();
        row("insert 1k (auto-save off)", t1 - t0, 1000, "docs");
    }

    /* --- single insert 10k --- */
    {
        auto t0 = now_us();
        for (int i = 0; i < N; i++) {
            Doc d;
            d.set_int("i", i);
            d.set_str("name", "user" + std::to_string(i));
            bench.insert(d);
        }
        auto t1 = now_us();
        row("insert x N (auto-save off)", t1 - t0, N, "docs");
    }

    /* --- insert_many (one save) --- */
    {
        auto& batch = db->collection("batch");
        std::vector<Doc> docs;
        docs.reserve(N);
        for (int i = 0; i < N; i++) {
            Doc d;
            d.set_int("i", i);
            docs.push_back(d);
        }
        auto t0 = now_us();
        batch.insert_many(docs);
        auto t1 = now_us();
        row("insert_many N", t1 - t0, N, "docs");
    }

    /* --- find x10 --- */
    {
        Doc q;
        q.set_int("i", 1234);
        auto t0 = now_us();
        int found = 0;
        for (int r = 0; r < 10; r++) {
            auto res = bench.find(q);
            found += (int)res.size();
        }
        auto t1 = now_us();
        row("find x10 (match on i)", t1 - t0, 10, "queries");
        std::printf("  (found %d)\n", found);
    }

    /* --- save (to a real file) --- */
    std::string path = "/tmp/utinydb_cpp_bench.json";
    {
        auto fdb = Database::open(path);
        auto& col = fdb->collection("bench");
        std::vector<Doc> docs;
        docs.reserve(N);
        for (int i = 0; i < N; i++) {
            Doc d;
            d.set_int("i", i);
            d.set_str("name", "user" + std::to_string(i));
            docs.push_back(d);
        }
        col.insert_many(docs);
        auto t0 = now_us();
        bool ok = fdb->save();
        auto t1 = now_us();
        row("save N (atomic)", t1 - t0, N, "docs");
        if (!ok) std::printf("  (save FAILED)\n");
    }

    /* --- reload --- */
    {
        auto t0 = now_us();
        auto fdb = Database::open(path);
        auto t1 = now_us();
        int n = fdb ? fdb->collection("bench").count() : -1;
        row("reload N", t1 - t0, N, "docs");
        std::printf("  (reloaded %d docs)\n", n);
    }

    std::remove(path.c_str());
    std::printf("==================================================\n");
    std::printf("done\n");
    return 0;
}
