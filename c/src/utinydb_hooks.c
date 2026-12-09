/*
 * utinydb_hooks.c — before/after middleware hooks (python parity).
 *
 * A collection keeps an ordered list of (event, callback, user)
 * nodes. Callbacks run in registration order; a non-zero return
 * aborts the surrounding operation with UTINYDB_ERR_HOOK.
 */

#include "utinydb.h"
#include "utinydb_internal.h"

#include <stdlib.h>
#include <string.h>

static int event_valid(int event)
{
    return event >= UTINYDB_HOOK_BEFORE_INSERT &&
           event <= UTINYDB_HOOK_AFTER_DELETE;
}

void utdb__hooks_free(UCollection *col)
{
    if (!col || !col->hooks) return;
    UtHookNode *n = col->hooks;
    while (n) {
        UtHookNode *next = n->next;
        free(n);
        n = next;
    }
    col->hooks = NULL;
}

int utdb__has_hooks(const UCollection *col, int event)
{
    if (!col) return 0;
    for (const UtHookNode *n = col->hooks; n; n = n->next)
        if (n->event == event) return 1;
    return 0;
}

static UtHookNode *node_new(int event, int is_ops)
{
    UtHookNode *n = (UtHookNode *)calloc(1, sizeof *n);
    if (!n) return NULL;
    n->event = event;
    n->is_ops = is_ops;
    return n;
}

static int hooks_append(UCollection *col, UtHookNode *node)
{
    if (!col->hooks) {
        col->hooks = node;
        return 0;
    }
    UtHookNode *tail = col->hooks;
    while (tail->next) tail = tail->next;
    tail->next = node;
    return 0;
}

int ucol_register_hook(UCollection *col, UtHookEvent event,
                       UtDocHookFn fn, void *user)
{
    if (!col || !fn || !event_valid(event)) {
        if (col && col->db)
            ((UTinyDB *)col->db)->last_error = UTINYDB_ERR_INVALID;
        return -1;
    }
    UtHookNode *n = node_new(event, 0);
    if (!n) {
        if (col->db) ((UTinyDB *)col->db)->last_error = UTINYDB_ERR_MEMORY;
        return -1;
    }
    n->fn.doc_fn = fn;
    n->user = user;
    return hooks_append(col, n);
}

int ucol_register_ops_hook(UCollection *col, UtHookEvent event,
                           UtOpsHookFn fn, void *user)
{
    if (!col || !fn || event != UTINYDB_HOOK_BEFORE_UPDATE) {
        if (col && col->db)
            ((UTinyDB *)col->db)->last_error = UTINYDB_ERR_INVALID;
        return -1;
    }
    UtHookNode *n = node_new(event, 1);
    if (!n) {
        if (col->db) ((UTinyDB *)col->db)->last_error = UTINYDB_ERR_MEMORY;
        return -1;
    }
    n->fn.ops_fn = fn;
    n->user = user;
    return hooks_append(col, n);
}

int utdb__run_before_doc(UCollection *col, int event, UDoc **doc)
{
    if (!col || !doc || !*doc) return 0;
    for (UtHookNode *n = col->hooks; n; n = n->next) {
        if (n->event != event || n->is_ops) continue;
        UDoc *replacement = NULL;
        int rc = n->fn.doc_fn(n->user, *doc, &replacement);
        if (rc != 0) {
            if (replacement) udoc_free(replacement); /* not used */
            return rc;
        }
        if (replacement) {
            udoc_free(*doc);
            *doc = replacement;
        }
    }
    return 0;
}

int utdb__run_after_doc(UCollection *col, int event, UDoc *doc)
{
    if (!col || !doc) return 0;
    for (UtHookNode *n = col->hooks; n; n = n->next) {
        if (n->event != event || n->is_ops) continue;
        UDoc *ignored = NULL;
        int rc = n->fn.doc_fn(n->user, doc, &ignored);
        if (rc != 0) return rc;
        /* after_* hooks cannot substitute the document */
        if (ignored) udoc_free(ignored);
    }
    return 0;
}

int utdb__run_ops_hook(UCollection *col, int event,
                       const UOp *ops, size_t count)
{
    if (!col || !ops) return 0;
    for (UtHookNode *n = col->hooks; n; n = n->next) {
        if (n->event != event || !n->is_ops) continue;
        int rc = n->fn.ops_fn(n->user, ops, count);
        if (rc != 0) return rc;
    }
    return 0;
}
