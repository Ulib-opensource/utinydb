package utinydb;

/**
 * Transaction with snapshot/rollback semantics (python
 * {@code Transaction} parity).
 *
 * <p>Created by {@link Database#begin()}: the database is snapshotted
 * into a private in-memory shadow; {@link #collection(String)}
 * handles write to the shadow, so reads on the main handle keep
 * seeing pre-transaction data. {@link #commit()} swaps the shadow in
 * and persists with one save — a failed write restores the previous
 * state and throws {@link TransactionException}. {@link #rollback()}
 * discards the shadow; the main handle is never touched.</p>
 *
 * <p>Nested {@code begin()} joins the outermost transaction: its
 * commit/rollback are no-op joins and its handles write into the
 * same shadow. Closing an unfinished outermost transaction (try/
 * with-resources) rolls it back — abandoning a transaction discards
 * it (documented).</p>
 */
public final class Transaction implements AutoCloseable {
    private final Database db;
    private Database shadow;             // outermost only
    private Transaction outer;
    private final boolean nested;
    private boolean committed;
    private boolean rolledBack;

    Transaction(Database db) {
        if (db == null) {
            throw new TransactionException("null database");
        }
        this.db = db;
        if (db.txDepth > 0) {
            // Nested: join the outermost transaction (python).
            this.outer = db.activeTx;
            if (this.outer == null || this.outer.shadow == null) {
                throw new TransactionException(
                    "inconsistent transaction state");
            }
            this.nested = true;
            return;
        }
        String json = Json.write(db, false);
        Database s = Database.memory();
        if (!Json.parse(s, json)) {
            throw new TransactionException("cannot snapshot database");
        }
        this.shadow = s;
        this.nested = false;
        db.txDepth = 1;
        db.activeTx = this;
    }

    /** Handle on the transaction snapshot (creates on first use). */
    public Collection collection(String name) {
        Database target = nested ? outer.shadow : shadow;
        if (target == null) {
            throw new TransactionException("transaction already finished");
        }
        return target.collection(name);
    }

    /**
     * Outermost only: swap + save. Throws {@link TransactionException}
     * when already finished or when the write failed (state restored).
     * Nested commit is a no-op join.
     */
    public void commit() {
        if (nested) {
            return;                       // join: outermost decides
        }
        if (committed || rolledBack || shadow == null) {
            throw new TransactionException("transaction already finished");
        }
        boolean prevDirty = db.dirty;
        db.swapCollections(shadow);
        db.dirty = true;
        db.invalidateCache(null);
        boolean ok = db.save();
        if (!ok) {
            // Write failed — restore the pre-transaction state
            // (python: TransactionError + rollback).
            shadow.swapCollections(db);
            db.dirty = prevDirty;
            db.txDepth = 0;
            db.activeTx = null;
            rolledBack = true;
            shadow = null;                // drops the post-tx data
            throw new TransactionException(
                "commit failed, transaction rolled back");
        }
        db.txDepth = 0;
        db.activeTx = null;
        committed = true;
        shadow = null;                    // releases the OLD main data
    }

    /**
     * Outermost only: discard the snapshot. Nested rollback is a
     * no-op join. Throws {@link TransactionException} when already
     * finished.
     */
    public void rollback() {
        if (nested) {
            return;                       // join: outermost decides
        }
        if (committed || rolledBack) {
            throw new TransactionException("transaction already finished");
        }
        db.txDepth = 0;
        db.activeTx = null;
        shadow = null;                    // main was never mutated
        rolledBack = true;
    }

    /** True when this transaction joins an outer one. */
    public boolean nested() {
        return nested;
    }

    /** True while the transaction can still commit/rollback. */
    public boolean active() {
        return !committed && !rolledBack;
    }

    /**
     * Try-with-resources hook: an unfinished outermost transaction
     * is rolled back (never throws for an already-finished one).
     */
    @Override
    public void close() {
        if (active() && !nested) {
            rollback();
        }
    }
}
