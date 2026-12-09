/* Transactions — snapshot/rollback (python transaction.py parity).
 *
 * begin() serializes the database into a private in-memory shadow;
 * Transaction::collection() handles are shadow collections (main
 * reads keep seeing pre-transaction data). commit() swaps the
 * shadow's collections into the main handle and saves once — a
 * failed save swaps the previous state back and throws
 * TransactionError (python: write failure -> rollback +
 * TransactionError). rollback() discards the shadow; the main
 * handle is never touched.
 *
 * Nested begin() joins the outermost transaction: its
 * commit/rollback are no-ops and its handles write into the SAME
 * shadow (python nested join). */

#include "utinydb.hpp"

namespace utinydb {

Transaction::Transaction(Database *db) : db_(db)
{
    if (!db_) {
        throw TransactionError("null database");
    }
    if (db_->tx_depth_ > 0) {
        /* Nested: join the outermost transaction (python). */
        outer_ = db_->active_tx_;
        if (!outer_ || !outer_->shadow_) {
            throw TransactionError("inconsistent transaction state");
        }
        nested_ = true;
        return;
    }
    std::string json = detail_json_write(*db_, false);
    std::unique_ptr<Database> shadow = Database::memory();
    if (!detail_json_parse(*shadow, json)) {
        throw TransactionError("cannot snapshot database");
    }
    shadow_ = std::move(shadow);
    db_->tx_depth_ = 1;
    db_->active_tx_ = this;
}

Transaction::~Transaction()
{
    /* Abandoning an unfinished outermost transaction rolls it back
     * (documented — python relies on the context manager). */
    if (!nested_ && active()) {
        try {
            rollback();
        } catch (...) {
            /* destructor must not throw */
        }
    }
}

Collection &Transaction::collection(const std::string &name)
{
    Database *target = nested_ ? outer_->shadow_.get() : shadow_.get();
    if (!target) {
        throw TransactionError("transaction already finished");
    }
    return target->collection(name);
}

void Transaction::commit()
{
    if (nested_) {
        return;                       /* join: outermost decides */
    }
    if (committed_ || rolled_back_) {
        throw TransactionError("transaction already finished");
    }
    if (!shadow_) {
        throw TransactionError("transaction already finished");
    }

    const bool prev_dirty = db_->dirty_;
    std::swap(db_->collections_, shadow_->collections_);
    /* the collections came from the shadow handle — rebind them to
     * the main db (Collection::db_ drives auto-save / back-refs) */
    for (auto &c : db_->collections_) {
        c->db_ = db_;
    }
    db_->dirty_ = true;
    db_->invalidate_cache("");
    if (!db_->save()) {
        /* Write failed — restore the pre-transaction state
         * (python: TransactionError + rollback). */
        std::swap(db_->collections_, shadow_->collections_);
        db_->dirty_ = prev_dirty;
        db_->tx_depth_ = 0;
        db_->active_tx_ = nullptr;
        rolled_back_ = true;
        shadow_.reset();              /* drops the post-tx data */
        throw TransactionError(
            "commit failed, transaction rolled back");
    }
    db_->tx_depth_ = 0;
    db_->active_tx_ = nullptr;
    committed_ = true;
    shadow_.reset();                  /* releases the OLD main data */
}

void Transaction::rollback()
{
    if (nested_) {
        return;                       /* join: outermost decides */
    }
    if (committed_ || rolled_back_) {
        throw TransactionError("transaction already finished");
    }
    db_->tx_depth_ = 0;
    db_->active_tx_ = nullptr;
    /* Main was never mutated — discarding the shadow is enough. */
    shadow_.reset();
    rolled_back_ = true;
}

Transaction Database::begin()
{
    return Transaction(this);
}

}   /* namespace utinydb */
