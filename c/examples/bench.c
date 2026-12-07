/*
 * bench.c — micro-benchmarks: insert 100/1k/10k, insert_many,
 * save/reload, find by field. Run with `make bench`.
 */

#include "utinydb.h"

#include <stdio.h>
#include <time.h>
#include <string.h>

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1.0e6;
}

static void bench_insert(int n)
{
    UTinyDB *db = utinydb_memory();
    UCollection *c = utinydb_collection(db, "bench");
    double t0 = now_ms();
    for (int i = 0; i < n; i++) {
        UDoc *d = udoc_new();
        udoc_set_int(d, "i", i);
        udoc_set_str(d, "name", "someone");
        udoc_set_dbl(d, "score", i * 1.5);
        ucol_insert(c, d);
        udoc_free(d);
    }
    double t1 = now_ms();
    uprintf("  insert %6d docs        : %8.2f ms  (%.0f docs/s)\n",
            n, t1 - t0, n / ((t1 - t0) / 1000.0 + 1e-9));
    utinydb_close(db);
}

static void bench_insert_many(int n)
{
    UTinyDB *db = utinydb_memory();
    UCollection *c = utinydb_collection(db, "bench");
    UDoc **docs = (UDoc **)malloc(sizeof(UDoc *) * (size_t)n);
    const UDoc **ptrs = (const UDoc **)malloc(sizeof(UDoc *) * (size_t)n);
    for (int i = 0; i < n; i++) {
        docs[i] = udoc_new();
        udoc_set_int(docs[i], "i", i);
        ptrs[i] = docs[i];
    }
    double t0 = now_ms();
    int got = ucol_insert_many(c, ptrs, (size_t)n);
    double t1 = now_ms();
    uprintf("  insert_many %5d docs   : %8.2f ms  (%d inserted)\n",
            n, t1 - t0, got);
    for (int i = 0; i < n; i++) udoc_free(docs[i]);
    free(docs);
    free(ptrs);
    utinydb_close(db);
}

static void bench_find(int n)
{
    UTinyDB *db = utinydb_memory();
    UCollection *c = utinydb_collection(db, "bench");
    for (int i = 0; i < n; i++) {
        UDoc *d = udoc_new();
        udoc_set_int(d, "i", i);
        udoc_set_int(d, "grp", i % 10);
        ucol_insert(c, d);
        udoc_free(d);
    }
    UDoc *q = udoc_new();
    udoc_set_int(q, "grp", 7);
    double t0 = now_ms();
    int hits = 0;
    for (int rep = 0; rep < 10; rep++) {
        UVec *r = ucol_find(c, q);
        hits = uvec_size(r);
        uvec_free(r);
    }
    double t1 = now_ms();
    uprintf("  find x10 in %5d docs   : %8.2f ms  (%d hits each)\n",
            n, t1 - t0, hits);
    udoc_free(q);
    utinydb_close(db);
}

static void bench_save_reload(int n)
{
    const char *p = "/tmp/utinydb_bench.json";
    remove(p);
    UTinyDB *db = utinydb_open_opts(p, 0, 0);   /* compact, no auto-save */
    UCollection *c = utinydb_collection(db, "bench");
    for (int i = 0; i < n; i++) {
        UDoc *d = udoc_new();
        udoc_set_int(d, "i", i);
        udoc_set_str(d, "name", "a name for the document");
        ucol_insert(c, d);
        udoc_free(d);
    }
    double t0 = now_ms();
    int ok = utinydb_save(db);
    double t1 = now_ms();
    uprintf("  save %6d docs         : %8.2f ms  (ok=%d)\n", n, t1 - t0, ok);
    utinydb_close(db);

    t0 = now_ms();
    UTinyDB *db2 = utinydb_open(p);
    t1 = now_ms();
    uprintf("  reload %6d docs       : %8.2f ms  (ok=%d)\n",
            n, t1 - t0, db2 != NULL);
    if (db2) utinydb_close(db2);
    remove(p);
}

static void bench_query(int n)
{
    UTinyDB *db = utinydb_memory();
    UCollection *c = utinydb_collection(db, "bench");
    for (int i = 0; i < n; i++) {
        UDoc *d = udoc_new();
        udoc_set_int(d, "i", i);
        udoc_set_int(d, "grp", i % 10);
        ucol_insert(c, d);
        udoc_free(d);
    }
    UQuery *q = uq_new();
    uq_add_int(q, UQ_GTE, "grp", 9);
    double t0 = now_ms();
    size_t hits = 0;
    for (int rep = 0; rep < 10; rep++)
        hits = ucol_count_where(c, q);
    double t1 = now_ms();
    uprintf("  query x10 in %5d docs : %8.2f ms  (%zu hits)\n",
            n, t1 - t0, hits);
    uq_free(q);
    utinydb_close(db);
}

int main(void)
{
    uprintf("%s", "UTinyDB benchmarks (single run, indicative numbers)\n");
    uprintf("%s", "==================================================\n");
    uprintf("%s", "\n[insert_one]\n");
    bench_insert(100);
    bench_insert(1000);
    bench_insert(10000);

    uprintf("%s", "\n[insert_many]\n");
    bench_insert_many(1000);
    bench_insert_many(10000);

    uprintf("%s", "\n[find by field]\n");
    bench_find(1000);
    bench_find(10000);

    uprintf("%s", "\n[query engine]\n");
    bench_query(10000);

    uprintf("%s", "\n[save / reload]\n");
    bench_save_reload(1000);
    bench_save_reload(10000);

    uprintf("%s", "\nDone.\n");
    return 0;
}
