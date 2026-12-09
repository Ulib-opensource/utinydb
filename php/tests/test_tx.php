<?php
declare(strict_types=1);

use UtinyDB\Database;
use UtinyDB\Doc;
use UtinyDB\OpenOptions;
use UtinyDB\Transaction;
use UtinyDB\TransactionError;

/**
 * Transactions — port of python/tests/test_transactions_extended.py.
 *
 * Nested join, exception rollback, write-failure rollback (read-only
 * open = the failing-save seam), double commit/rollback rejection,
 * commit persistence, rollback leaving the file untouched. The
 * python thread test maps to the documented lock serialization.
 */

/** memory db with users/Alice (python fixture) */
function tx_seed(): Database
{
    $db = Database::memory();
    $a = new Doc();
    $a->setStr('name', 'Alice');
    $a->setInt('age', 25);
    $db->collection('users')->insert($a);
    return $db;
}

function tx_count_named(Database $db, string $name): int
{
    $cond = new Doc();
    $cond->setStr('name', $name);
    return count($db->collection('users')->find($cond));
}

function test_tx_nested_shares_outer_commit(): void
{
    $db = tx_seed();
    $outer = $db->begin();
    {
        $inner = $db->begin();
        check($inner->nested(), 'inner is nested');
        $d = new Doc();
        $d->setStr('name', 'Inner');
        $inner['users']->insert($d);
        // inner goes out of scope — join no-op (destructors)
    }
    $outer->commit();
    eq($db->collection('users')->count(), 2, 'Alice + Inner');
}

function test_tx_nested_rollback_discards_everything(): void
{
    $db = tx_seed();
    $outer = $db->begin();
    $d1 = new Doc();
    $d1->setStr('name', 'Outer');
    $outer['users']->insert($d1);

    $inner = $db->begin();
    check($inner->nested(), 'inner is nested');
    $d2 = new Doc();
    $d2->setStr('name', 'Inner');
    $inner['users']->insert($d2);

    /* simulated exception: inner rollback = join no-op, the OUTER
     * rollback discards everything (python __exit__) */
    $inner->rollback();
    $outer->rollback();
    eq($db->collection('users')->count(), 1, 'only Alice');
}

function test_tx_nested_handle_writes_to_outer(): void
{
    $db = tx_seed();
    $outer = $db->begin();
    {
        $inner = $db->begin();
        $d = new Doc();
        $d->setStr('name', 'Via nested handle');
        $inner['users']->insert($d);
    }
    $outer->commit();
    eq(tx_count_named($db, 'Via nested handle'), 1, 'written via inner');
}

function test_tx_commit_failure_restores_state(): void
{
    $path = ut_tmp('tx_php_fail.json');
    ut_delete($path);

    // seed the file
    $db = Database::open($path);
    notNull($db, 'open create');
    $a = new Doc();
    $a->setStr('name', 'Alice');
    $db->collection('users')->insert($a);
    check($db->save(), 'seed saved');
    unset($db);

    // reopen READ-ONLY: the commit's save is the failing write
    $opts = new OpenOptions();
    $opts->readOnly = true;
    $db = Database::open($path, $opts);
    notNull($db, 'open read-only');
    eq(throws(function () use ($db) {
        $tx = $db->begin();
        $c = new Doc();
        $c->setStr('name', 'Charlie');
        $tx['users']->insert($c);
        $tx->commit();
    }), TransactionError::class, 'commit fails on read-only');
    check(!$db->inTransaction(), 'depth reset');
    eq(tx_count_named($db, 'Alice'), 1, 'Alice survives');
    eq(tx_count_named($db, 'Charlie'), 0, 'Charlie discarded');
    eq($db->collection('users')->count(), 1, 'one doc');
    ut_delete($path);
}

function test_tx_double_commit_rejected(): void
{
    $db = tx_seed();
    $tx = $db->begin();
    $d = new Doc();
    $d->setStr('name', 'X');
    $tx['users']->insert($d);
    $tx->commit();
    eq(throws(fn () => $tx->commit()), TransactionError::class,
       'second commit throws');
}

function test_tx_commit_after_rollback_rejected(): void
{
    $db = tx_seed();
    $tx = $db->begin();
    $d = new Doc();
    $d->setStr('name', 'X');
    $tx['users']->insert($d);
    $tx->rollback();
    eq(throws(fn () => $tx->commit()), TransactionError::class,
       'commit after rollback throws');
}

function test_tx_commit_is_saved(): void
{
    $path = ut_tmp('tx_php_save.json');
    ut_delete($path);

    $db = Database::open($path);
    notNull($db, 'open create');
    $a = new Doc();
    $a->setStr('name', 'Alice');
    $db->collection('users')->insert($a);
    $tx = $db->begin();
    $c = new Doc();
    $c->setStr('name', 'Committed');
    $tx['users']->insert($c);
    $tx->commit();
    unset($tx, $db);

    $db2 = Database::open($path);
    notNull($db2, 'reopen');
    eq(tx_count_named($db2, 'Committed'), 1, 'committed row on disk');
    ut_delete($path);
}

function test_tx_rollback_keeps_file_unchanged(): void
{
    $path = ut_tmp('tx_php_rollback.json');
    ut_delete($path);

    $db = Database::open($path);
    notNull($db, 'open create');
    $a = new Doc();
    $a->setStr('name', 'Alice');
    $db->collection('users')->insert($a);
    $tx = $db->begin();
    $g = new Doc();
    $g->setStr('name', 'Ghost');
    $tx['users']->insert($g);
    $tx->rollback();
    unset($tx, $db);

    $db2 = Database::open($path);
    notNull($db2, 'reopen');
    eq(tx_count_named($db2, 'Ghost'), 0, 'no Ghost on disk');
    eq(tx_count_named($db2, 'Alice'), 1, 'Alice on disk');
    ut_delete($path);
}

function test_tx_scope_helper(): void
{
    // Database::transaction(): commit on clean exit …
    $db = tx_seed();
    $r = $db->transaction(function (Transaction $tx) {
        $d = new Doc();
        $d->setStr('name', 'Scoped');
        $tx['users']->insert($d);
        return 42;
    });
    eq($r, 42, 'callback result returned');
    eq($db->collection('users')->count(), 2, 'committed');

    // … rollback + rethrow on exception
    try {
        $db->transaction(function (Transaction $tx) {
            $d = new Doc();
            $d->setStr('name', 'Doomed');
            $tx['users']->insert($d);
            throw new RuntimeException('boom');
        });
        check(false, 'exception should propagate');
    } catch (RuntimeException $e) {
        eq($e->getMessage(), 'boom', 'exception propagated');
    }
    eq(tx_count_named($db, 'Doomed'), 0, 'rolled back');
    eq($db->collection('users')->count(), 2, 'unchanged');
}
