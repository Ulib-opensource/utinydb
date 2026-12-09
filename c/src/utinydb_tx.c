/* Transactions (python transaction.py parity).
 *
 * Snapshot semantics: begin() serializes the database into a private
 * in-memory shadow; tx_collection() handles are shadow collections
 * (the main handle keeps serving pre-transaction data). commit()
 * swaps the shadow's collections into the main handle and persists
 * with ONE atomic write — a failed write swaps the previous state
 * back and reports UTINYDB_ERR_TRANSACTION (python: write failure ->
 * rollback + TransactionError). rollback() just discards the shadow,
 * so the main handle (schema, hooks, cache) is never touched.
 *
 * Nested begin() joins the outermost transaction: its
 * commit/rollback are no-ops and its tx_collection() handles write
 * into the SAME shadow (python nested join). */

#include "utinydb_internal.h"

#include <stdlib.h>
#include <string.h>

struct UTinyDBTx {
    UTinyDB     *db;         /* main handle (never freed here)      */
    UTinyDB     *shadow;     /* snapshot db (outermost only)        */
    UTinyDBTx   *outer;      /* outermost tx (nested joins)         */
    int          nested;
    int          committed;
    int          rolled_back;
};

/* Swap the collection arrays of two databases (ownership moves). */
static void utdb__swap_cols(UTinyDB *a, UTinyDB *b)
{
    UCollection **c = a->collections;
    size_t n = a->col_count, cap = a->col_capacity;
    a->collections = b->collections;
    a->col_count = b->col_count;
    a->col_capacity = b->col_capacity;
    b->collections = c;
    b->col_count = n;
    b->col_capacity = cap;
}

/* Release the snapshot db (transaction finished or failed). The
 * tx struct itself stays alive until utinydb_tx_free() so a second
 * commit/rollback reports "already finished" instead of crashing. */
static void utdb__tx_drop_shadow(UTinyDBTx *tx)
{
    if (tx->shadow) {
        utinydb_close(tx->shadow);   /* memory db: frees collections */
        tx->shadow = NULL;
    }
}

UTinyDBTx *utinydb_begin(UTinyDB *db)
{
    if (!db) {
        return NULL;
    }
    utdb__lock(db);
    if (db->tx_depth > 0) {
        /* Nested: join the outermost transaction (python). */
        UTinyDBTx *outer = (UTinyDBTx *)db->active_tx;
        if (!outer || !outer->shadow) {
            db->last_error = UTINYDB_ERR_TRANSACTION;
            utdb__unlock(db);
            return NULL;
        }
        UTinyDBTx *tx = (UTinyDBTx *)utdb__malloc(sizeof *tx);
        if (!tx) {
            db->last_error = UTINYDB_ERR_MEMORY;
            utdb__unlock(db);
            return NULL;
        }
        memset(tx, 0, sizeof *tx);
        tx->db = db;
        tx->outer = outer;
        tx->nested = 1;
        utdb__unlock(db);
        return tx;
    }

    char *json = utinydb__json_write(db, 0);
    if (!json) {
        db->last_error = UTINYDB_ERR_MEMORY;
        utdb__unlock(db);
        return NULL;
    }
    UTinyDB *shadow = utinydb_memory();
    int ok = utinydb__json_parse(shadow, json);
    utdb__free(json);
    if (!ok) {
        utinydb_close(shadow);
        db->last_error = UTINYDB_ERR_JSON;
        utdb__unlock(db);
        return NULL;
    }
    UTinyDBTx *tx = (UTinyDBTx *)utdb__malloc(sizeof *tx);
    if (!tx) {
        utinydb_close(shadow);
        db->last_error = UTINYDB_ERR_MEMORY;
        utdb__unlock(db);
        return NULL;
    }
    memset(tx, 0, sizeof *tx);
    tx->db = db;
    tx->shadow = shadow;
    db->tx_depth = 1;
    db->active_tx = tx;
    utdb__unlock(db);
    return tx;
}

UCollection *utinydb_tx_collection(UTinyDBTx *tx, const char *name)
{
    if (!tx || !name) {
        return NULL;
    }
    UTinyDB *target = tx->nested ? tx->outer->shadow : tx->shadow;
    if (!target) {
        return NULL;                    /* already finished */
    }
    return utinydb_collection(target, name);
}

int utinydb_tx_is_nested(const UTinyDBTx *tx)
{
    return tx ? tx->nested : 0;
}

int utinydb_tx_active(const UTinyDBTx *tx)
{
    if (!tx) {
        return 0;
    }
    return !(tx->committed || tx->rolled_back);
}

int utinydb_tx_commit(UTinyDBTx *tx)
{
    if (!tx) {
        return -1;
    }
    UTinyDB *db = tx->db;
    if (tx->nested) {
        return 0;                       /* join: outermost decides */
    }
    if (tx->committed || tx->rolled_back) {
        db->last_error = UTINYDB_ERR_TRANSACTION;
        return -1;
    }
    if (!tx->shadow) {
        db->last_error = UTINYDB_ERR_TRANSACTION;
        return -1;
    }

    utdb__lock(db);
    int prev_dirty = db->dirty;
    utdb__swap_cols(db, tx->shadow);    /* main <- snapshot data   */
    /* the collections came from the shadow handle — rebind them to
     * the main db (col->db drives locking / auto-save / cache) */
    for (size_t i = 0; i < db->col_count; i++) {
        db->collections[i]->db = db;
    }
    db->dirty = 1;
    utdb__cache_invalidate(db, NULL);
    int ok = utinydb_save(db);
    if (!ok) {
        /* Write failed — restore the pre-transaction state
         * (python: TransactionError + rollback). */
        utdb__swap_cols(db, tx->shadow);
        db->dirty = prev_dirty;
        db->tx_depth = 0;
        db->active_tx = NULL;
        tx->rolled_back = 1;
        utdb__unlock(db);
        utdb__tx_drop_shadow(tx);       /* drops the post-tx data  */
        db->last_error = UTINYDB_ERR_TRANSACTION;
        return -1;
    }
    db->tx_depth = 0;
    db->active_tx = NULL;
    tx->committed = 1;
    utdb__unlock(db);
    /* Shadow now holds the OLD main data — release it. */
    utdb__tx_drop_shadow(tx);
    return 0;
}

int utinydb_tx_rollback(UTinyDBTx *tx)
{
    if (!tx) {
        return -1;
    }
    UTinyDB *db = tx->db;
    if (tx->nested) {
        return 0;                       /* join: outermost decides */
    }
    if (tx->committed || tx->rolled_back) {
        db->last_error = UTINYDB_ERR_TRANSACTION;
        return -1;
    }
    utdb__lock(db);
    db->tx_depth = 0;
    db->active_tx = NULL;
    utdb__unlock(db);
    /* Main was never mutated — discarding the shadow is enough. */
    utdb__tx_drop_shadow(tx);
    return 0;
}

void utinydb_tx_free(UTinyDBTx *tx)
{
    if (!tx) {
        return;
    }
    if (!tx->nested && !tx->committed && !tx->rolled_back) {
        /* Abandoning an unfinished transaction rolls it back
         * (documented — python leaves it to the GC's context
         * manager; here it is explicit and safe). */
        (void)utinydb_tx_rollback(tx);
    }
    utdb__free(tx);
}
