<?php
declare(strict_types=1);

namespace UtinyDB;

/**
 * Transaction with snapshot/rollback semantics (python Transaction
 * parity).
 *
 * Created by {@see Database::begin()}: the database is snapshotted
 * into a private in-memory shadow; {@see collection()} handles write
 * to the shadow, so reads on the main handle keep seeing
 * pre-transaction data. {@see commit()} swaps the shadow in and
 * persists with one save — a failed write restores the previous
 * state and throws {@see TransactionError}. {@see rollback()}
 * discards the shadow; the main handle is never touched.
 *
 * Nested begin() joins the outermost transaction: its commit/
 * rollback are no-op joins and its handles write into the same
 * shadow. Destroying an unfinished outermost transaction rolls it
 * back (abandoning a transaction discards it — documented).
 *
 * ArrayAccess gives python's tx['users'] syntax:
 * <code>$tx['users']->insert($doc);</code>
 */
final class Transaction implements \ArrayAccess
{
    private Database $db;
    private ?Database $shadow = null;      // outermost only
    private ?Transaction $outer = null;
    private bool $nested = false;
    private bool $committed = false;
    private bool $rolledBack = false;

    /** @internal created by Database::begin() */
    public function __construct(Database $db)
    {
        $this->db = $db;
        if ($db->txDepth > 0) {
            // Nested: join the outermost transaction (python).
            $outer = $db->activeTx;
            if ($outer === null || $outer->shadow === null) {
                throw new TransactionError('inconsistent transaction state');
            }
            $this->nested = true;
            $this->outer = $outer;
            return;
        }
        $json = Json::write($db, false);
        $shadow = Database::memory();
        if (!Json::parse($shadow, $json)) {
            throw new TransactionError('cannot snapshot database');
        }
        $this->shadow = $shadow;
        $db->txDepth = 1;
        $db->activeTx = $this;
    }

    /**
     * Abandoning an unfinished outermost transaction rolls it back
     * (documented — python relies on the with-block).
     */
    public function __destruct()
    {
        if (!$this->nested && $this->active()) {
            try {
                $this->rollback();
            } catch (\Throwable $e) {
                // destructors must not throw
            }
        }
    }

    /** Handle on the transaction snapshot (creates on first use). */
    public function collection(string $name): Collection
    {
        $target = $this->nested ? $this->outer->shadow : $this->shadow;
        if ($target === null) {
            throw new TransactionError('transaction already finished');
        }
        return $target->collection($name);
    }

    /* ---- ArrayAccess: $tx['users'] (python tx['users']) ---- */

    public function offsetExists(mixed $offset): bool
    {
        $target = $this->nested ? $this->outer->shadow : $this->shadow;
        return $target !== null
            && $target->findCollection((string) $offset) !== null;
    }

    public function offsetGet(mixed $offset): Collection
    {
        return $this->collection((string) $offset);
    }

    public function offsetSet(mixed $offset, mixed $value): void
    {
        throw new TransactionError(
            'transaction collections are not assignable');
    }

    public function offsetUnset(mixed $offset): void
    {
        throw new TransactionError(
            'transaction collections are not droppable');
    }

    /**
     * Outermost only: swap + save. Throws TransactionException when
     * already finished or when the write failed (state restored).
     * Nested commit is a no-op join.
     */
    public function commit(): void
    {
        if ($this->nested) {
            return;                       // join: outermost decides
        }
        if ($this->committed || $this->rolledBack
                || $this->shadow === null) {
            throw new TransactionError('transaction already finished');
        }
        $prevDirty = $this->db->isDirty();
        $this->db->swapCollections($this->shadow);
        $this->db->markDirty();
        $this->db->invalidateCache(null);
        $ok = $this->db->save();
        if (!$ok) {
            // Write failed — restore the pre-transaction state
            // (python: TransactionError + rollback).
            $this->shadow->swapCollections($this->db);
            $this->db->setDirty($prevDirty);
            $this->db->txDepth = 0;
            $this->db->activeTx = null;
            $this->rolledBack = true;
            $this->shadow = null;         // drops the post-tx data
            throw new TransactionError(
                'commit failed, transaction rolled back');
        }
        $this->db->txDepth = 0;
        $this->db->activeTx = null;
        $this->committed = true;
        $this->shadow = null;             // releases the OLD main data
    }

    /**
     * Outermost only: discard the snapshot. Nested rollback is a
     * no-op join. Throws TransactionError when already finished.
     */
    public function rollback(): void
    {
        if ($this->nested) {
            return;                       // join: outermost decides
        }
        if ($this->committed || $this->rolledBack) {
            throw new TransactionError('transaction already finished');
        }
        $this->db->txDepth = 0;
        $this->db->activeTx = null;
        $this->shadow = null;             // main was never mutated
        $this->rolledBack = true;
    }

    /** True when this transaction joins an outer one. */
    public function nested(): bool
    {
        return $this->nested;
    }

    /** True while the transaction can still commit/rollback. */
    public function active(): bool
    {
        return !$this->committed && !$this->rolledBack;
    }
}
