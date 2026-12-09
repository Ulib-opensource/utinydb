/*
 * test_hooks.c — before/after middleware hooks
 * (python collection.before|after / HookManager parity).
 */

#include "utinydb.h"

#include <stdio.h>
#include <string.h>

/* HC = hook-check: feeds utest's per-TEST pass/fail */
#define HC(cond, msg)                                                 \
    do {                                                              \
        if (!(cond)) {                                                \
            utest_current_failed = 1;                                 \
            printf("  FAIL %s:%d: %s (%s)\n", __FILE__, __LINE__,      \
                   msg, #cond);                                       \
        }                                                             \
    } while (0)

/* ------------------------------------------------------------ *
 * helpers / callback contexts
 * ------------------------------------------------------------ */

typedef struct {
    int  fired;
    char last_name[64];
    int  abort_rc;      /* non-zero -> hook aborts the operation */
} HookCtx;

static int before_insert_set_status(void *user, UDoc *doc,
                                    UDoc **replacement)
{
    HookCtx *ctx = (HookCtx *)user;
    (void)replacement;
    ctx->fired++;
    udoc_set_str(doc, "status", "active");
    return 0;
}

static int before_insert_reject(void *user, UDoc *doc,
                                UDoc **replacement)
{
    HookCtx *ctx = (HookCtx *)user;
    (void)doc;
    (void)replacement;
    ctx->fired++;
    return 1;           /* abort: python hook raising an exception */
}

static int before_insert_replace(void *user, UDoc *doc,
                                 UDoc **replacement)
{
    HookCtx *ctx = (HookCtx *)user;
    (void)doc;
    ctx->fired++;
    UDoc *fresh = udoc_new();
    udoc_set_str(fresh, "name", "replaced");
    *replacement = fresh;
    return 0;
}

static int after_insert_log(void *user, UDoc *doc,
                            UDoc **replacement)
{
    HookCtx *ctx = (HookCtx *)user;
    (void)replacement;
    ctx->fired++;
    const char *name = udoc_get_str(doc, "name");
    if (name) {
        strncpy(ctx->last_name, name, sizeof ctx->last_name - 1);
        ctx->last_name[sizeof ctx->last_name - 1] = '\0';
    }
    return 0;
}

static int before_update_inject(void *user, UDoc *patch,
                                UDoc **replacement)
{
    HookCtx *ctx = (HookCtx *)user;
    (void)replacement;
    ctx->fired++;
    udoc_set_str(patch, "touched", "yes");
    return 0;
}

static int before_update_abort(void *user, UDoc *patch,
                               UDoc **replacement)
{
    HookCtx *ctx = (HookCtx *)user;
    (void)patch;
    (void)replacement;
    ctx->fired++;
    return 1;
}

static int after_update_observe(void *user, UDoc *doc,
                                UDoc **replacement)
{
    HookCtx *ctx = (HookCtx *)user;
    (void)replacement;
    ctx->fired++;
    long long age = udoc_get_int(doc, "age");
    snprintf(ctx->last_name, sizeof ctx->last_name, "%lld", age);
    return 0;
}

static int before_delete_observe(void *user, UDoc *doc,
                                 UDoc **replacement)
{
    HookCtx *ctx = (HookCtx *)user;
    (void)replacement;
    ctx->fired++;
    snprintf(ctx->last_name, sizeof ctx->last_name, "%d",
             doc->_id);
    return 0;
}

static int after_delete_observe(void *user, UDoc *doc,
                                UDoc **replacement)
{
    HookCtx *ctx = (HookCtx *)user;
    (void)replacement;
    ctx->fired++;
    /* the doc still holds its data after removal from the array */
    const char *name = udoc_get_str(doc, "name");
    snprintf(ctx->last_name, sizeof ctx->last_name, "%s",
             name ? name : "?");
    return 0;
}

static int ops_hook_observe(void *user, const UOp *ops, size_t count)
{
    HookCtx *ctx = (HookCtx *)user;
    (void)ops;
    ctx->fired++;
    snprintf(ctx->last_name, sizeof ctx->last_name, "%zu", count);
    return 0;
}

static int ops_hook_abort(void *user, const UOp *ops, size_t count)
{
    HookCtx *ctx = (HookCtx *)user;
    (void)ops;
    (void)count;
    ctx->fired++;
    return 1;
}

/* order tracking: two hooks appending to one counter */
typedef struct {
    int seq;
    int first_at;
    int second_at;
} OrderCtx;

static int order_first(void *user, UDoc *doc, UDoc **replacement)
{
    OrderCtx *o = (OrderCtx *)user;
    (void)doc;
    (void)replacement;
    if (o->first_at == 0) o->first_at = ++o->seq;
    return 0;
}

static int order_second(void *user, UDoc *doc, UDoc **replacement)
{
    OrderCtx *o = (OrderCtx *)user;
    (void)doc;
    (void)replacement;
    if (o->second_at == 0) o->second_at = ++o->seq;
    return 0;
}

/* ------------------------------------------------------------ */

static void test_hooks_before_insert(void)
{
    printf("test_hooks_before_insert\n");
    UTinyDB *db = utinydb_memory();
    UCollection *col = utinydb_collection(db, "users");
    HookCtx ctx;
    memset(&ctx, 0, sizeof ctx);
    HC(ucol_register_hook(col, UTINYDB_HOOK_BEFORE_INSERT,
                          before_insert_set_status, &ctx) == 0,
       "register before_insert");

    UDoc *in = udoc_new();
    udoc_set_str(in, "name", "Alice");
    UDoc *out = ucol_insert(col, in);
    udoc_free(in);
    HC(out != NULL, "insert ok");
    HC(ctx.fired == 1, "hook fired");
    HC(strcmp(udoc_get_str(out, "status"), "active") == 0,
       "hook transformed the doc");
    HC(col->count == 1, "doc stored");
    utinydb_close(db);
}

static void test_hooks_after_insert(void)
{
    printf("test_hooks_after_insert\n");
    UTinyDB *db = utinydb_memory();
    UCollection *col = utinydb_collection(db, "users");
    HookCtx ctx;
    memset(&ctx, 0, sizeof ctx);
    ucol_register_hook(col, UTINYDB_HOOK_AFTER_INSERT,
                       after_insert_log, &ctx);

    UDoc *in = udoc_new();
    udoc_set_str(in, "name", "Alice");
    UDoc *out = ucol_insert(col, in);
    udoc_free(in);
    HC(out != NULL, "insert ok");
    HC(ctx.fired == 1, "after hook fired");
    HC(strcmp(ctx.last_name, "Alice") == 0, "saw the stored doc");
    utinydb_close(db);
}

static void test_hooks_before_update(void)
{
    printf("test_hooks_before_update\n");
    UTinyDB *db = utinydb_memory();
    UCollection *col = utinydb_collection(db, "users");
    UDoc *seed = udoc_new();
    udoc_set_str(seed, "name", "Alice");
    ucol_insert(col, seed);
    udoc_free(seed);

    HookCtx ctx;
    memset(&ctx, 0, sizeof ctx);
    ucol_register_hook(col, UTINYDB_HOOK_BEFORE_UPDATE,
                       before_update_inject, &ctx);
    HookCtx actx;
    memset(&actx, 0, sizeof actx);
    ucol_register_hook(col, UTINYDB_HOOK_AFTER_UPDATE,
                       after_update_observe, &actx);

    UDoc *patch = udoc_new();
    udoc_set_int(patch, "age", 25);
    int n = ucol_update(col, NULL, patch);
    udoc_free(patch);
    HC(n == 1, "one doc updated");
    HC(ctx.fired == 1 && actx.fired == 1,
       "before + after hooks fired");
    UDoc *got = ucol_get(col, 1);
    HC(udoc_get_int(got, "age") == 25, "patch applied");
    HC(strcmp(udoc_get_str(got, "touched"), "yes") == 0,
       "before_update transformed the payload");
    HC(strcmp(actx.last_name, "25") == 0, "after_update saw commit");
    utinydb_close(db);
}

static void test_hooks_reject_insert(void)
{
    printf("test_hooks_reject_insert\n");
    UTinyDB *db = utinydb_memory();
    UCollection *col = utinydb_collection(db, "users");
    HookCtx ctx;
    memset(&ctx, 0, sizeof ctx);
    ucol_register_hook(col, UTINYDB_HOOK_BEFORE_INSERT,
                       before_insert_reject, &ctx);

    UDoc *in = udoc_new();
    udoc_set_int(in, "age", 25);
    UDoc *out = ucol_insert(col, in);
    udoc_free(in);
    HC(out == NULL, "insert rejected");
    HC(utinydb_last_error(db) == UTINYDB_ERR_HOOK, "ERR_HOOK");
    HC(col->count == 0, "nothing stored");
    HC(ctx.fired == 1, "hook fired");
    utinydb_close(db);
}

static void test_hooks_reject_update(void)
{
    printf("test_hooks_reject_update\n");
    UTinyDB *db = utinydb_memory();
    UCollection *col = utinydb_collection(db, "users");
    UDoc *seed = udoc_new();
    udoc_set_int(seed, "age", 1);
    ucol_insert(col, seed);
    udoc_free(seed);

    HookCtx ctx;
    memset(&ctx, 0, sizeof ctx);
    ucol_register_hook(col, UTINYDB_HOOK_BEFORE_UPDATE,
                       before_update_abort, &ctx);

    UDoc *patch = udoc_new();
    udoc_set_int(patch, "age", 99);
    int n = ucol_update(col, NULL, patch);
    udoc_free(patch);
    HC(n == -1, "update aborted");
    HC(utinydb_last_error(db) == UTINYDB_ERR_HOOK, "ERR_HOOK");
    HC(udoc_get_int(ucol_get(col, 1), "age") == 1,
       "doc unchanged (no half update)");
    utinydb_close(db);
}

static void test_hooks_replace_payload(void)
{
    printf("test_hooks_replace_payload\n");
    UTinyDB *db = utinydb_memory();
    UCollection *col = utinydb_collection(db, "t");
    HookCtx ctx;
    memset(&ctx, 0, sizeof ctx);
    ucol_register_hook(col, UTINYDB_HOOK_BEFORE_INSERT,
                       before_insert_replace, &ctx);

    UDoc *in = udoc_new();
    udoc_set_str(in, "name", "original");
    UDoc *out = ucol_insert(col, in);
    udoc_free(in);
    HC(out != NULL, "insert ok");
    HC(ctx.fired == 1, "hook fired");
    HC(strcmp(udoc_get_str(out, "name"), "replaced") == 0,
       "replacement used");
    HC(col->count == 1, "one doc");
    utinydb_close(db);
}

static void test_hooks_delete(void)
{
    printf("test_hooks_delete\n");
    UTinyDB *db = utinydb_memory();
    UCollection *col = utinydb_collection(db, "users");
    UDoc *a = udoc_new();
    udoc_set_str(a, "name", "Alice");
    ucol_insert(col, a);
    udoc_free(a);
    UDoc *b = udoc_new();
    udoc_set_str(b, "name", "Bob");
    ucol_insert(col, b);
    udoc_free(b);

    HookCtx before;
    memset(&before, 0, sizeof before);
    ucol_register_hook(col, UTINYDB_HOOK_BEFORE_DELETE,
                       before_delete_observe, &before);
    HookCtx after;
    memset(&after, 0, sizeof after);
    ucol_register_hook(col, UTINYDB_HOOK_AFTER_DELETE,
                       after_delete_observe, &after);

    int n = ucol_delete(col, NULL);
    HC(n == 2, "both deleted");
    HC(before.fired == 2, "before_delete fired per doc");
    HC(after.fired == 2, "after_delete fired per doc");
    HC(strcmp(after.last_name, "Bob") == 0,
       "after_delete saw the removed doc's data");
    HC(col->count == 0, "collection empty");
    utinydb_close(db);
}

static void test_hooks_ops(void)
{
    printf("test_hooks_ops\n");
    UTinyDB *db = utinydb_memory();
    UCollection *col = utinydb_collection(db, "t");
    UDoc *seed = udoc_new();
    udoc_set_int(seed, "n", 1);
    ucol_insert(col, seed);
    udoc_free(seed);

    HookCtx ctx;
    memset(&ctx, 0, sizeof ctx);
    HC(ucol_register_ops_hook(col, UTINYDB_HOOK_BEFORE_UPDATE,
                              ops_hook_observe, &ctx) == 0,
       "register ops hook");

    UDoc *q = udoc_new();          /* empty query = match all */
    UOp ops[1];
    ops[0] = utinydb_op_increment("n", 4);
    int n = ucol_update_ops(col, q, ops, 1);
    utinydb_op_free(&ops[0]);
    HC(n == 1, "ops update applied");
    HC(ctx.fired == 1, "ops hook fired");
    HC(strcmp(ctx.last_name, "1") == 0, "saw the op list");
    HC(udoc_get_int(ucol_get(col, 1), "n") == 5, "value incremented");

    /* abort path */
    HookCtx actx;
    memset(&actx, 0, sizeof actx);
    ucol_register_ops_hook(col, UTINYDB_HOOK_BEFORE_UPDATE,
                           ops_hook_abort, &actx);
    ops[0] = utinydb_op_increment("n", 10);
    n = ucol_update_ops(col, q, ops, 1);
    utinydb_op_free(&ops[0]);
    HC(n == -1, "ops update aborted");
    HC(utinydb_last_error(db) == UTINYDB_ERR_HOOK, "ERR_HOOK");
    HC(udoc_get_int(ucol_get(col, 1), "n") == 5, "value unchanged");
    udoc_free(q);
    utinydb_close(db);
}

static void test_hooks_order(void)
{
    printf("test_hooks_order\n");
    UTinyDB *db = utinydb_memory();
    UCollection *col = utinydb_collection(db, "t");
    OrderCtx o;
    memset(&o, 0, sizeof o);
    ucol_register_hook(col, UTINYDB_HOOK_BEFORE_INSERT,
                       order_first, &o);
    ucol_register_hook(col, UTINYDB_HOOK_BEFORE_INSERT,
                       order_second, &o);

    UDoc *d = udoc_new();
    udoc_set_str(d, "v", "x");
    UDoc *out = ucol_insert(col, d);
    udoc_free(d);
    HC(out != NULL, "insert ok");
    HC(o.first_at == 1 && o.second_at == 2,
       "hooks run in registration order");
    utinydb_close(db);
}

static void test_hooks_by_id_paths(void)
{
    printf("test_hooks_by_id_paths\n");
    UTinyDB *db = utinydb_memory();
    UCollection *col = utinydb_collection(db, "t");
    UDoc *seed = udoc_new();
    udoc_set_int(seed, "n", 1);
    UDoc *stored = ucol_insert(col, seed);
    udoc_free(seed);
    int id = stored->_id;

    HookCtx ctx;
    memset(&ctx, 0, sizeof ctx);
    ucol_register_hook(col, UTINYDB_HOOK_BEFORE_UPDATE,
                       before_update_inject, &ctx);
    ucol_register_hook(col, UTINYDB_HOOK_BEFORE_DELETE,
                       before_delete_observe, &ctx);

    UDoc *patch = udoc_new();
    udoc_set_int(patch, "n", 2);
    int rc = ucol_update_by_id(col, id, patch);
    udoc_free(patch);
    HC(rc == 1, "update_by_id ran");
    HC(strcmp(udoc_get_str(ucol_get(col, id), "touched"), "yes") == 0,
       "update_by_id fired before_update");

    rc = ucol_delete_by_id(col, id);
    HC(rc == 1, "delete_by_id ran");
    HC(ctx.fired == 2, "delete_by_id fired before_delete");
    HC(col->count == 0, "doc gone");
    utinydb_close(db);
}
