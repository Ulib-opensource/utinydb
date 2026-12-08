/*
 * test_cache.c — query result cache (python QueryCache parity).
 *
 * The C find() returns live document pointers, so a cache entry
 * borrows those pointers too — invalidation on every mutation
 * guarantees a hit is always exactly what a fresh find returns.
 */

#include "utinydb.h"

#include <stdio.h>

#define CC(cond, msg)                                                 \
    do {                                                              \
        if (!(cond)) {                                                \
            utest_current_failed = 1;                                 \
            printf("  FAIL %s:%d: %s (%s)\n", __FILE__, __LINE__,      \
                   msg, #cond);                                       \
        }                                                             \
    } while (0)

static UDoc *q_int(const char *field, long long v)
{
    UDoc *d = udoc_new();
    udoc_set_int(d, field, v);
    return d;
}

static void test_cache_hit(void)
{
    printf("test_cache_hit\n");
    UTinyDB *db = utinydb_memory();
    CC(utinydb_enable_query_cache(db, 4) == 0, "enable");
    UCollection *c = utinydb_collection(db, "users");
    UDoc *a = udoc_new();
    udoc_set_str(a, "name", "Alice");
    udoc_set_int(a, "age", 30);
    ucol_insert(c, a);
    udoc_free(a);
    UDoc *b = udoc_new();
    udoc_set_str(b, "name", "Bob");
    udoc_set_int(b, "age", 20);
    ucol_insert(c, b);
    udoc_free(b);

    UDoc *cond = q_int("age", 30);
    long hits0 = utinydb_query_cache_hits(db);
    long misses0 = utinydb_query_cache_misses(db);

    UVec *r1 = ucol_find(c, cond);
    CC(utinydb_query_cache_misses(db) == misses0 + 1, "miss #1");
    UVec *r2 = ucol_find(c, cond);
    CC(utinydb_query_cache_hits(db) == hits0 + 1, "hit #1");
    CC(uvec_count(r1) == 1 && uvec_count(r2) == 1, "1 result each");
    CC(uvec_get_doc(r1, 0) == uvec_get_doc(r2, 0),
       "hit returns the same live doc");
    uvec_free(r1);
    uvec_free(r2);
    udoc_free(cond);
    utinydb_close(db);
}

static void test_invalidation(void)
{
    printf("test_invalidation\n");
    UTinyDB *db = utinydb_memory();
    utinydb_enable_query_cache(db, 8);
    UCollection *c = utinydb_collection(db, "users");
    UDoc *seed = udoc_new();
    udoc_set_str(seed, "name", "Alice");
    udoc_set_int(seed, "age", 30);
    ucol_insert(c, seed);
    udoc_free(seed);

    UDoc *cond = q_int("age", 30);

    /* insert invalidates */
    UVec *r = ucol_find(c, cond);
    CC(uvec_count(r) == 1, "1 before insert");
    uvec_free(r);
    UDoc *eve = udoc_new();
    udoc_set_str(eve, "name", "Eve");
    udoc_set_int(eve, "age", 30);
    ucol_insert(c, eve);
    udoc_free(eve);
    r = ucol_find(c, cond);
    CC(uvec_count(r) == 2, "insert invalidated (2 now)");
    uvec_free(r);

    /* update invalidates */
    UDoc *patch = udoc_new();
    udoc_set_int(patch, "age", 20);
    UDoc *nameq = udoc_new();
    udoc_set_str(nameq, "name", "Alice");
    ucol_update(c, nameq, patch);
    udoc_free(nameq);
    udoc_free(patch);
    UDoc *c30 = q_int("age", 30);
    r = ucol_find(c, c30);
    CC(uvec_count(r) == 1, "update invalidated (Eve only)");
    uvec_free(r);
    udoc_free(c30);

    /* delete invalidates */
    UDoc *delq = udoc_new();
    udoc_set_str(delq, "name", "Eve");
    CC(ucol_delete(c, delq) == 1, "deleted Eve");
    udoc_free(delq);
    r = ucol_find(c, cond);
    CC(uvec_count(r) == 0, "delete invalidated (none left)");
    uvec_free(r);

    /* clear invalidates */
    UDoc *c20 = q_int("age", 20);
    r = ucol_find(c, c20);
    CC(uvec_count(r) == 1, "Alice at 20");
    uvec_free(r);
    ucol_clear(c);
    r = ucol_find(c, c20);
    CC(uvec_count(r) == 0, "clear invalidated");
    uvec_free(r);

    udoc_free(c20);
    udoc_free(cond);
    utinydb_close(db);
}

static void test_invalidation_scoped(void)
{
    printf("test_invalidation_scoped\n");
    UTinyDB *db = utinydb_memory();
    utinydb_enable_query_cache(db, 8);
    UCollection *posts = utinydb_collection(db, "posts");
    UCollection *users = utinydb_collection(db, "users");
    UDoc *p = udoc_new();
    udoc_set_int(p, "age", 30);
    ucol_insert(posts, p);
    udoc_free(p);

    UDoc *cond = q_int("age", 30);
    UVec *rm = ucol_find(posts, cond);      /* miss -> cached */
    uvec_free(rm);
    long hits0 = utinydb_query_cache_hits(db);
    UVec *r = ucol_find(posts, cond);
    CC(utinydb_query_cache_hits(db) == hits0 + 1, "posts hit");
    uvec_free(r);

    /* mutate users — posts cache must survive */
    UDoc *u = udoc_new();
    udoc_set_int(u, "age", 99);
    ucol_insert(users, u);
    udoc_free(u);
    r = ucol_find(posts, cond);
    CC(utinydb_query_cache_hits(db) == hits0 + 2,
       "posts cache untouched by users mutation");
    uvec_free(r);
    udoc_free(cond);
    utinydb_close(db);
}

static void test_disable_enable(void)
{
    printf("test_disable_enable\n");
    UTinyDB *db = utinydb_memory();
    utinydb_enable_query_cache(db, 8);
    UCollection *c = utinydb_collection(db, "users");
    UDoc *seed = udoc_new();
    udoc_set_int(seed, "age", 30);
    ucol_insert(c, seed);
    udoc_free(seed);

    utinydb_disable_query_cache(db);
    CC(utinydb_query_cache_enabled(db) == 0, "disabled");
    UDoc *cond = q_int("age", 30);
    UVec *r0 = ucol_find(c, cond);
    uvec_free(r0);
    long hits = utinydb_query_cache_hits(db);
    UVec *r = ucol_find(c, cond);
    uvec_free(r);
    CC(utinydb_query_cache_hits(db) == hits,
       "no new hits while disabled");

    CC(utinydb_enable_query_cache(db, 8) == 0, "re-enable");
    r = ucol_find(c, cond);                 /* repopulates (miss) */
    uvec_free(r);
    r = ucol_find(c, cond);                 /* now a hit */
    uvec_free(r);
    CC(utinydb_query_cache_hits(db) == hits + 1, "hit after re-enable");
    udoc_free(cond);
    utinydb_close(db);
}

static void test_size_bound(void)
{
    printf("test_size_bound\n");
    UTinyDB *db = utinydb_memory();
    CC(utinydb_enable_query_cache(db, 2) == 0, "size 2");
    UCollection *c = utinydb_collection(db, "c");
    for (long long i = 0; i < 10; i++) {
        UDoc *d = udoc_new();
        udoc_set_int(d, "v", i);
        ucol_insert(c, d);
        udoc_free(d);
    }
    for (long long i = 0; i < 10; i++) {
        UDoc *cond = q_int("v", i);
        UVec *r = ucol_find(c, cond);
        uvec_free(r);
        udoc_free(cond);
    }
    CC(utinydb_query_cache_size(db) <= 2, "bounded by max_size");

    /* bad size */
    CC(utinydb_enable_query_cache(db, 0) == -1, "size < 1 rejected");
    CC(utinydb_last_error(db) == UTINYDB_ERR_INVALID, "INVALID");
    utinydb_close(db);
}

static void test_find_all_not_cached(void)
{
    printf("test_find_all_not_cached\n");
    UTinyDB *db = utinydb_memory();
    utinydb_enable_query_cache(db, 8);
    UCollection *c = utinydb_collection(db, "users");
    UDoc *seed = udoc_new();
    udoc_set_int(seed, "age", 30);
    ucol_insert(c, seed);
    udoc_free(seed);

    long misses0 = utinydb_query_cache_misses(db);
    long size0 = utinydb_query_cache_size(db);
    UVec *r1 = ucol_find(c, NULL);   /* find_all: NULL condition */
    UVec *r2 = ucol_find(c, NULL);
    CC(uvec_count(r1) == 1 && uvec_count(r2) == 1, "2 results");
    CC(utinydb_query_cache_misses(db) == misses0,
       "NULL condition never counted (not cached)");
    CC(utinydb_query_cache_size(db) == size0,
       "NULL condition never stored");
    uvec_free(r1);
    uvec_free(r2);
    utinydb_close(db);
}

static void test_clear_and_counters(void)
{
    printf("test_clear_and_counters\n");
    UTinyDB *db = utinydb_memory();
    utinydb_enable_query_cache(db, 8);
    UCollection *c = utinydb_collection(db, "users");
    UDoc *seed = udoc_new();
    udoc_set_int(seed, "age", 30);
    ucol_insert(c, seed);
    udoc_free(seed);

    UDoc *cond = q_int("age", 30);
    UVec *r = ucol_find(c, cond);
    uvec_free(r);
    CC(utinydb_query_cache_size(db) == 1, "one entry");
    long hits = utinydb_query_cache_hits(db);

    utinydb_clear_query_cache(db);
    CC(utinydb_query_cache_size(db) == 0, "cleared");
    CC(utinydb_query_cache_hits(db) == hits,
       "counters untouched by clear");

    r = ucol_find(c, cond);
    uvec_free(r);
    CC(utinydb_query_cache_size(db) == 1, "repopulated");
    udoc_free(cond);
    utinydb_close(db);
}

static void test_drop_invalidates(void)
{
    printf("test_drop_invalidates\n");
    UTinyDB *db = utinydb_memory();
    utinydb_enable_query_cache(db, 8);
    UCollection *c = utinydb_collection(db, "users");
    UDoc *seed = udoc_new();
    udoc_set_int(seed, "age", 30);
    ucol_insert(c, seed);
    udoc_free(seed);
    UDoc *cond = q_int("age", 30);
    UVec *r = ucol_find(c, cond);
    uvec_free(r);
    CC(utinydb_query_cache_size(db) == 1, "cached");

    CC(utinydb_drop(db, "users") == 1, "dropped");
    CC(utinydb_query_cache_size(db) == 0, "drop invalidated");
    udoc_free(cond);
    utinydb_close(db);
}
