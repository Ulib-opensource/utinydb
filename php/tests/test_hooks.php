<?php
declare(strict_types=1);

/**
 * Before/after middleware hooks
 * (python collection.before|after / HookManager parity).
 *
 * PHP aborts a hook by throwing (python raises) — it propagates out
 * of the operation the same way.
 */

use UtinyDB\Collection;
use UtinyDB\Database;
use UtinyDB\Doc;

/** Counts hook fires and remembers the last seen value. */
final class HookCtx
{
    public int $fired = 0;
    public string $last = '';
}

function test_hooks_before_insert(): void
{
    $db = Database::memory();
    $users = $db->collection('users');
    $ctx = new HookCtx();
    $users->before('insert', function (Doc $d) use ($ctx): ?Doc {
        $ctx->fired++;
        $d->setStr('status', 'active');
        return null;                      // keep (mutated) doc
    });

    $in = new Doc();
    $in->setStr('name', 'Alice');
    $out = $users->insert($in);
    eq($ctx->fired, 1, 'hook fired');
    eq($out->getStr('status'), 'active', 'hook transformed the doc');
    eq($users->docCount(), 1, 'doc stored');
}

function test_hooks_after_insert(): void
{
    $db = Database::memory();
    $users = $db->collection('users');
    $ctx = new HookCtx();
    $users->after('insert', function (Doc $d) use ($ctx): void {
        $ctx->fired++;
        $ctx->last = $d->getStr('name');
    });

    $in = new Doc();
    $in->setStr('name', 'Alice');
    $users->insert($in);
    eq($ctx->fired, 1, 'after hook fired');
    eq($ctx->last, 'Alice', 'saw the stored doc');
}

function test_hooks_before_update(): void
{
    $db = Database::memory();
    $users = $db->collection('users');
    $seed = new Doc();
    $seed->setStr('name', 'Alice');
    $users->insert($seed);

    $before = new HookCtx();
    $after = new HookCtx();
    $users->before('update', function (Doc $payload) use ($before): ?Doc {
        $before->fired++;
        $payload->setStr('touched', 'yes');
        return null;
    });
    $users->after('update', function (Doc $d) use ($after): void {
        $after->fired++;
        $after->last = (string) $d->getInt('age');
    });

    $patch = new Doc();
    $patch->setInt('age', 25);
    eq($users->update(new Doc(), $patch), 1, 'one doc updated');
    eq($before->fired, 1, 'before_update fired');
    eq($after->fired, 1, 'after_update fired');
    $got = $users->get(1);
    eq($got->getInt('age'), 25, 'patch applied');
    eq($got->getStr('touched'), 'yes',
        'before_update transformed the payload');
    eq($after->last, '25', 'after_update saw commit');
}

function test_hooks_reject_insert(): void
{
    $db = Database::memory();
    $users = $db->collection('users');
    $ctx = new HookCtx();
    $users->before('insert', function (Doc $d) use ($ctx): ?Doc {
        $ctx->fired++;
        throw new RuntimeException('name is required');
    });

    $in = new Doc();
    $in->setInt('age', 25);
    $threw = false;
    try {
        $users->insert($in);
    } catch (RuntimeException $e) {
        $threw = true;
    }
    check($threw, 'insert rejected (hook threw)');
    eq($ctx->fired, 1, 'hook fired');
    eq($users->docCount(), 0, 'nothing stored');
}

function test_hooks_reject_update(): void
{
    $db = Database::memory();
    $users = $db->collection('users');
    $seed = new Doc();
    $seed->setInt('age', 1);
    $users->insert($seed);

    $ctx = new HookCtx();
    $users->before('update', function (Doc $d) use ($ctx): ?Doc {
        $ctx->fired++;
        throw new RuntimeException('blocked');
    });

    $patch = new Doc();
    $patch->setInt('age', 99);
    $threw = false;
    try {
        $users->update(new Doc(), $patch);
    } catch (RuntimeException $e) {
        $threw = true;
    }
    check($threw, 'update aborted');
    eq($users->get(1)->getInt('age'), 1,
        'doc unchanged (no half update)');
}

function test_hooks_replace_payload(): void
{
    $db = Database::memory();
    $col = $db->collection('t');
    $ctx = new HookCtx();
    $col->before('insert', function (Doc $d) use ($ctx): Doc {
        $ctx->fired++;
        $fresh = new Doc();
        $fresh->setStr('name', 'replaced');
        return $fresh;                     // substitute
    });

    $in = new Doc();
    $in->setStr('name', 'original');
    $out = $col->insert($in);
    eq($ctx->fired, 1, 'hook fired');
    eq($out->getStr('name'), 'replaced', 'replacement used');
    eq($col->docCount(), 1, 'one doc');
}

function test_hooks_delete(): void
{
    $db = Database::memory();
    $users = $db->collection('users');
    $a = new Doc();
    $a->setStr('name', 'Alice');
    $users->insert($a);
    $b = new Doc();
    $b->setStr('name', 'Bob');
    $users->insert($b);

    $before = new HookCtx();
    $after = new HookCtx();
    $users->before('delete', function (Doc $d) use ($before): ?Doc {
        $before->fired++;
        $before->last = (string) $d->getId();
        return null;                       // return discarded
    });
    $users->after('delete', function (Doc $d) use ($after): void {
        $after->fired++;
        $after->last = $d->getStr('name');
    });

    eq($users->remove(new Doc()), 2, 'both deleted');
    eq($before->fired, 2, 'before_delete fired per doc');
    eq($after->fired, 2, 'after_delete fired per doc');
    eq($after->last, 'Bob',
        'after_delete saw the removed doc\'s data');
    eq($users->docCount(), 0, 'collection empty');
}

function test_hooks_ops(): void
{
    $db = Database::memory();
    $col = $db->collection('t');
    $seed = new Doc();
    $seed->setInt('n', 1);
    $col->insert($seed);

    $ctx = new HookCtx();
    $col->beforeUpdateOps(function (array $ops) use ($ctx): void {
        $ctx->fired++;
        $ctx->last = (string) count($ops);
    });

    $ops = [\UtinyDB\Op::increment('n', 4)];
    eq($col->updateOps(new Doc(), $ops), 1, 'ops update applied');
    eq($ctx->fired, 1, 'ops hook fired');
    eq($ctx->last, '1', 'saw the op list');
    eq($col->get(1)->getInt('n'), 5, 'value incremented');

    // abort path: a throwing ops hook stops the update
    $col->beforeUpdateOps(function (array $ops): void {
        throw new RuntimeException('blocked');
    });
    $ops = [\UtinyDB\Op::increment('n', 10)];
    $threw = false;
    try {
        $col->updateOps(new Doc(), $ops);
    } catch (RuntimeException $e) {
        $threw = true;
    }
    check($threw, 'ops update aborted');
    eq($col->get(1)->getInt('n'), 5, 'value unchanged');
}

function test_hooks_order(): void
{
    $db = Database::memory();
    $col = $db->collection('t');
    $seq = 0;
    $firstAt = 0;
    $secondAt = 0;
    $col->before('insert', function (Doc $d) use (&$seq, &$firstAt): ?Doc {
        if ($firstAt === 0) {
            $firstAt = ++$seq;
        }
        return null;
    });
    $col->before('insert', function (Doc $d) use (&$seq, &$secondAt): ?Doc {
        if ($secondAt === 0) {
            $secondAt = ++$seq;
        }
        return null;
    });

    $d = new Doc();
    $d->setStr('v', 'x');
    $col->insert($d);
    eq($firstAt, 1, 'first hook ran first');
    eq($secondAt, 2, 'second hook ran second');
}

function test_hooks_by_id_paths(): void
{
    $db = Database::memory();
    $col = $db->collection('t');
    $seed = new Doc();
    $seed->setInt('n', 1);
    $stored = $col->insert($seed);
    $id = $stored->getId();

    $ctx = new HookCtx();
    $col->before('update', function (Doc $payload) use ($ctx): ?Doc {
        $ctx->fired++;
        $payload->setStr('touched', 'yes');
        return null;
    });
    $col->before('delete', function (Doc $d) use ($ctx): ?Doc {
        $ctx->fired++;
        return null;
    });

    $patch = new Doc();
    $patch->setInt('n', 2);
    check($col->updateById($id, $patch), 'updateById ran');
    eq($col->get($id)->getStr('touched'), 'yes',
        'updateById fired before_update');

    check($col->removeById($id), 'removeById ran');
    eq($ctx->fired, 2, 'removeById fired before_delete');
    eq($col->docCount(), 0, 'doc gone');
}
