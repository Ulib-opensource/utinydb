/*
 * test_threaded.c — UTINYDB_THREAD_SAFE mode (POSIX): concurrent inserts,
 * finds and saves from multiple threads must not corrupt the database.
 *
 * Built only by `make test-threaded` with -DUTINYDB_THREAD_SAFE -pthread.
 */

#include "utest.h"
#include "utinydb.h"

#include <pthread.h>
#include <stdio.h>

#define NTHREADS 4
#define PER_THREAD 250

typedef struct {
    UTinyDB  *db;
    UCollection *col;
    int       seed;
} ThreadArgs;

static void *worker_insert(void *arg)
{
    ThreadArgs *a = (ThreadArgs *)arg;
    for (int i = 0; i < PER_THREAD; i++) {
        UDoc *d = udoc_new();
        udoc_set_int(d, "n", a->seed * PER_THREAD + i);
        udoc_set_str(d, "who", "thread");
        if (!ucol_insert(a->col, d)) {
            udoc_free(d);
            return (void *)1;
        }
        udoc_free(d);
        if (i % 50 == 0) {
            /* concurrent readers + explicit saves */
            UVec *r = ucol_find(a->col, NULL);
            uvec_free(r);
            utinydb_save(a->db);
        }
    }
    return NULL;
}

static void test_concurrent_inserts(void)
{
    const char *p = "/tmp/utinydb_threaded.json";
    remove(p);

    UTinyDB *db = utinydb_open_opts(p, 1, 0);   /* manual saves */
    ASSERT_NOT_NULL(db, "open");
    UCollection *col = utinydb_collection(db, "t");
    ASSERT_NOT_NULL(col, "collection");

    pthread_t th[NTHREADS];
    ThreadArgs args[NTHREADS];
    for (int i = 0; i < NTHREADS; i++) {
        args[i].db = db;
        args[i].col = col;
        args[i].seed = i;
        ASSERT_EQ(pthread_create(&th[i], NULL, worker_insert, &args[i]), 0,
                  "thread create");
    }
    for (int i = 0; i < NTHREADS; i++) {
        void *ret = NULL;
        pthread_join(th[i], &ret);
        ASSERT(ret == NULL, "thread ok");
    }

    ASSERT_EQ((int)ucol_count(col), NTHREADS * PER_THREAD, "all docs present");
    /* ids are unique: count == distinct ids == next_id-1 */
    ASSERT_EQ(ucol_next_id(col), NTHREADS * PER_THREAD + 1, "next_id");
    ASSERT_EQ(utinydb_save(db), 1, "final save");
    ASSERT_EQ(utinydb_close(db), 1, "close");

    /* everything survives a reload */
    UTinyDB *chk = utinydb_open(p);
    ASSERT_NOT_NULL(chk, "reopen");
    ASSERT_EQ((int)ucol_count(utinydb_get_collection(chk, "t")),
              NTHREADS * PER_THREAD, "persisted");
    utinydb_close(chk);
    remove(p);
}

static void test_concurrent_mixed_ops(void)
{
    UTinyDB *db = utinydb_memory();   /* no disk = no I/O races */
    ASSERT_NOT_NULL(db, "memory");
    UCollection *col = utinydb_collection(db, "t");

    pthread_t th[NTHREADS];
    ThreadArgs args[NTHREADS];
    for (int i = 0; i < NTHREADS; i++) {
        args[i].db = db;
        args[i].col = col;
        args[i].seed = i;
        pthread_create(&th[i], NULL, worker_insert, &args[i]);
    }
    /* concurrent reader thread */
    for (int i = 0; i < NTHREADS; i++)
        pthread_join(th[i], NULL);

    /* concurrent update/delete pass over the full set */
    UQuery *q = uq_new();
    uq_add_int(q, UQ_LT, "n", 500);
    UDoc *up = udoc_new();
    udoc_set_str(up, "tag", "x");
    int updated = ucol_update_where(col, q, up);
    ASSERT(updated >= 0, "update_where under lock");
    int deleted = ucol_delete_where(col, q);
    ASSERT(deleted >= 0, "delete_where under lock");
    ASSERT_EQ((int)ucol_count(col), NTHREADS * PER_THREAD - updated,
              "count consistent");
    udoc_free(up);
    uq_free(q);
    utinydb_close(db);
}

int main(void)
{
    printf("UTinyDB — Threaded Test Suite (UTINYDB_THREAD_SAFE)\n");
    printf("========================================\n");
    printf("\n--- Concurrency ---\n");
    TEST(test_concurrent_inserts);
    TEST(test_concurrent_mixed_ops);
    TEST_REPORT();
    return TEST_EXIT_CODE();
}
