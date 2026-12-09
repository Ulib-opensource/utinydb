<?php
declare(strict_types=1);

/**
 * Query result cache (python QueryCache parity).
 *
 * PHP find() returns live Doc handles, so cache entries borrow
 * those references — invalidation on every mutation guarantees a
 * hit is always exactly what a fresh find would return.
 */

use UtinyDB\Database;
use UtinyDB\Doc;
use UtinyDB\FindOptions;
use UtinyDB\QueryCache;

function q_int(string $field, int $v): Doc
{
    $d = new Doc();
    $d->setInt($field, $v);
    return $d;
}

function test_cache_hit(): void
{
    $db = Database::memory();
    $cache = $db->enableQueryCache(4);
    $users = $db->collection('users');
    $a = new Doc();
    $a->setStr('name', 'Alice');
    $a->setInt('age', 30);
    $users->insert($a);
    $b = new Doc();
    $b->setStr('name', 'Bob');
    $b->setInt('age', 20);
    $users->insert($b);

    $cond = q_int('age', 30);
    $hits0 = $cache->hits();
    $misses0 = $cache->misses();

    $r1 = $users->find($cond);
    eq($cache->misses(), $misses0 + 1, 'miss #1');
    $r2 = $users->find($cond);
    eq($cache->hits(), $hits0 + 1, 'hit #1');
    eq(count($r1), 1, '1 result');
    eq(count($r2), 1, '1 result (hit)');
    check($r1[0] === $r2[0], 'hit returns the same live doc');
}

function test_invalidation_cache(): void
{
    $db = Database::memory();
    $db->enableQueryCache(8);
    $users = $db->collection('users');
    $seed = new Doc();
    $seed->setStr('name', 'Alice');
    $seed->setInt('age', 30);
    $users->insert($seed);

    $cond = q_int('age', 30);

    /* insert invalidates */
    $r = $users->find($cond);
    eq(count($r), 1, '1 before insert');
    $eve = new Doc();
    $eve->setStr('name', 'Eve');
    $eve->setInt('age', 30);
    $users->insert($eve);
    $r = $users->find($cond);
    eq(count($r), 2, 'insert invalidated (2 now)');

    /* update invalidates */
    $q = new Doc();
    $q->setStr('name', 'Alice');
    $patch = new Doc();
    $patch->setInt('age', 20);
    $users->update($q, $patch);
    $c30 = q_int('age', 30);
    $r = $users->find($c30);
    eq(count($r), 1, 'update invalidated (Eve only)');
    $c20 = q_int('age', 20);
    $r = $users->find($c20);
    eq(count($r), 1, 'Alice now 20');

    /* delete invalidates */
    $dq = new Doc();
    $dq->setStr('name', 'Eve');
    eq($users->remove($dq), 1, 'deleted Eve');
    $r = $users->find($cond);
    eq(count($r), 0, 'delete invalidated (none left)');

    /* clear invalidates */
    $r = $users->find($c20);
    eq(count($r), 1, 'Alice still 20');
    $users->clear();
    $r = $users->find($c20);
    eq(count($r), 0, 'clear invalidated');
}

function test_invalidation_scoped_cache(): void
{
    $db = Database::memory();
    $db->enableQueryCache(8);
    $posts = $db->collection('posts');
    $users = $db->collection('users');
    $p = new Doc();
    $p->setInt('age', 30);
    $posts->insert($p);

    $cond = q_int('age', 30);
    $posts->find($cond);                    // miss -> cached
    $hits0 = $db->queryCache()->hits();
    $posts->find($cond);
    eq($db->queryCache()->hits(), $hits0 + 1, 'posts hit');

    /* mutate users — posts cache must survive */
    $u = new Doc();
    $u->setInt('age', 99);
    $users->insert($u);
    $posts->find($cond);
    eq($db->queryCache()->hits(), $hits0 + 2,
        'posts cache untouched by users mutation');
}

function test_disable_enable_cache(): void
{
    $db = Database::memory();
    $cache = $db->enableQueryCache(8);
    $users = $db->collection('users');
    $seed = new Doc();
    $seed->setInt('age', 30);
    $users->insert($seed);

    $db->disableQueryCache();
    check(!$cache->enabled, 'disabled');
    $cond = q_int('age', 30);
    $users->find($cond);
    $hits = $cache->hits();
    $users->find($cond);
    eq($cache->hits(), $hits, 'no new hits while disabled');

    $db->enableQueryCache();
    $users->find($cond);                    // repopulates (miss)
    $users->find($cond);                    // now a hit
    eq($cache->hits(), $hits + 1, 'hit after re-enable');
}

function test_size_bound_cache(): void
{
    $db = Database::memory();
    $cache = $db->enableQueryCache(2);
    $c = $db->collection('c');
    for ($i = 0; $i < 10; $i++) {
        $d = new Doc();
        $d->setInt('v', $i);
        $c->insert($d);
    }
    for ($i = 0; $i < 10; $i++) {
        $c->find(q_int('v', $i));
    }
    check($cache->size() <= 2, 'bounded by max_size');

    /* size < 1 rejected when CREATED (python ValueError;
     * re-enabling an existing cache only flips `enabled`) */
    $db2 = Database::memory();
    $threw = false;
    try {
        $db2->enableQueryCache(0);
    } catch (InvalidArgumentException $e) {
        $threw = true;
    }
    check($threw, 'size < 1 rejected');
}

function test_options_part_of_key_cache(): void
{
    $db = Database::memory();
    $db->enableQueryCache(8);
    $users = $db->collection('users');
    $a = new Doc();
    $a->setInt('age', 30);
    $users->insert($a);
    $b = new Doc();
    $b->setInt('age', 30);
    $users->insert($b);

    $cond = q_int('age', 30);
    $o1 = (new FindOptions())->limit(1);
    $o2 = (new FindOptions())->limit(5);
    $r1 = $users->find($cond, $o1);
    $r2 = $users->find($cond, $o2);
    eq(count($r1), 1, 'limit 1');
    eq(count($r2), 2, 'limit 5');
    check($db->queryCache()->size() >= 2, 'options in the key');

    $r3 = $users->find($cond, $o1);
    eq(count($r3), 1, 'cached limit=1 hit');
}

function test_find_all_not_cached_cache(): void
{
    $db = Database::memory();
    $cache = $db->enableQueryCache(8);
    $users = $db->collection('users');
    $seed = new Doc();
    $seed->setInt('age', 30);
    $users->insert($seed);

    $misses0 = $cache->misses();
    $size0 = $cache->size();
    $r1 = $users->findAll();
    $r2 = $users->findAll();
    eq(count($r1), 1, '1 result');
    eq(count($r2), 1, '1 result');
    eq($cache->misses(), $misses0,
        'findAll never counted (not cached)');
    eq($cache->size(), $size0, 'findAll never stored');
}

function test_clear_and_drop_cache(): void
{
    $db = Database::memory();
    $cache = $db->enableQueryCache(8);
    $users = $db->collection('users');
    $seed = new Doc();
    $seed->setInt('age', 30);
    $users->insert($seed);

    $cond = q_int('age', 30);
    $users->find($cond);
    eq($cache->size(), 1, 'one entry');
    $hits = $cache->hits();

    $cache->clear();
    eq($cache->size(), 0, 'cleared');
    eq($cache->hits(), $hits, 'counters untouched by clear');

    $users->find($cond);
    eq($cache->size(), 1, 'repopulated');

    $db->drop('users');
    eq($cache->size(), 0, 'drop invalidated');
}
