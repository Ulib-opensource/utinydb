/*
 * test_alloc.c — custom allocator hooks + OOM failure model (fork).
 *
 * The documented failure model: an allocation failure prints to stderr
 * and exits(1). With utinydb_set_allocator() an embedder can plug a
 * pool/arena allocator; here we verify the hook is actually used for
 * every UTinyDB-owned allocation, and (in a child process) that a
 * failing allocator triggers the documented fatal path.
 */

#include "utest.h"
#include "utinydb.h"

#include <unistd.h>
#include <sys/wait.h>
#include <stdlib.h>

#ifdef __SANITIZE_ADDRESS__
#include <sanitizer/lsan_interface.h>
#endif

/* Counting allocator backed by libc */
static long alloc_calls = 0;
static long realloc_calls = 0;
static long free_calls = 0;

static void *count_malloc(size_t n) { alloc_calls++; return malloc(n); }
static void *count_realloc(void *p, size_t n) { realloc_calls++; return realloc(p, n); }
static void  count_free(void *p) { if (p) free_calls++; free(p); }

static void test_allocator_hooks_are_used(void)
{
    alloc_calls = realloc_calls = free_calls = 0;
    utinydb_set_allocator(count_malloc, count_realloc, count_free);

    UTinyDB *db = utinydb_memory();
    UCollection *c = utinydb_collection(db, "t");
    UDoc *d = udoc_new();
    udoc_set_str(d, "k", "some value that must be duplicated");
    udoc_set_int(d, "n", 1);
    ucol_insert(c, d);   /* clones: more allocations */
    udoc_free(d);
    /* enough docs to force the collection array to grow (16 -> 32) */
    for (int i = 0; i < 32; i++) {
        UDoc *e = udoc_new();
        udoc_set_int(e, "i", i);
        ucol_insert(c, e);
        udoc_free(e);
    }
    /* enough fields to force a document to grow (8 -> 16) */
    UDoc *big = udoc_new();
    for (int i = 0; i < 16; i++) {
        char key[8];
        snprintf(key, sizeof(key), "f%d", i);
        udoc_set_int(big, key, i);
    }
    ucol_insert(c, big);
    udoc_free(big);
    UVec *r = ucol_find(c, NULL);
    uvec_free(r);
    utinydb_close(db);

    ASSERT(alloc_calls > 0, "malloc hook used");
    ASSERT(realloc_calls > 0, "realloc hook used (growth)");
    ASSERT(free_calls > 0, "free hook used");

    /* reset to libc */
    utinydb_set_allocator(NULL, NULL, NULL);
    UTinyDB *db2 = utinydb_memory();
    ASSERT_NOT_NULL(db2, "works after reset");
    utinydb_close(db2);
}

/* Real failing allocators */
static void *fail_malloc(size_t n) { (void)n; return NULL; }
static void *fail_realloc(void *p, size_t n) { (void)p; (void)n; return NULL; }

static void test_oom_failure_model(void)
{
    pid_t pid = fork();
    ASSERT(pid >= 0, "fork available");
    if (pid == 0) {
        /* --- child process --- */
#ifdef __SANITIZE_ADDRESS__
        __lsan_disable();   /* parent's live allocations are not our leaks */
#endif
        freopen("/dev/null", "w", stderr);   /* swallow the OOM message */
        utinydb_set_allocator(fail_malloc, fail_realloc, NULL);
        UTinyDB *db = utinydb_memory();      /* first malloc fails -> exit(1) */
        (void)db;
        _exit(0);   /* must never get here */
    }
    int status = 0;
    waitpid(pid, &status, 0);
    ASSERT(WIFEXITED(status), "child exited");
    ASSERT_EQ(WEXITSTATUS(status), 1, "documented OOM exit code is 1");

    /* restore libc allocator in the parent */
    utinydb_set_allocator(NULL, NULL, NULL);
}
