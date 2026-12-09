<?php
declare(strict_types=1);

/**
 * upsert / distinct / group_by / aliases (feature parity with the
 * Python reference).
 */

use UtinyDB\Collection;
use UtinyDB\Database;
use UtinyDB\Doc;
use UtinyDB\GroupOpts;

function test_agg_upsert(): void
{
    $db = Database::memory();
    $c = $db->collection('t');

    $q = new Doc();
    $q->setStr('name', 'Alice');
    $data = new Doc();
    $data->setStr('name', 'Alice');
    $data->setInt('age', 30);

    $d1 = $c->upsert($q, $data);
    notNull($d1, 'upsert inserts when no match');
    eq($c->count(), 1, 'one doc');
    eq($d1->getInt('age'), 30, 'inserted payload');

    $data->setInt('age', 31);
    $d2 = $c->upsert($q, $data);
    notNull($d2, 'upsert finds match');
    eq($c->count(), 1, 'no duplicate created');
    eq($d1->getId(), $d2->getId(), 'same id');
    eq($d2->getInt('age'), 31, 'payload applied');
    check($d2->getStr('name') === 'Alice', 'name kept');
}

function test_agg_distinct(): void
{
    $db = Database::memory();
    $c = $db->collection('t');
    foreach (['admin', 'user', 'admin', 'user', 'guest'] as $r) {
        $d = new Doc();
        $d->setStr('role', $r);
        $c->insert($d);
    }
    $extra = new Doc();
    $extra->setInt('age', 9);
    $c->insert($extra);

    $v = $c->distinct('role');
    eq(count($v), 3, 'three distinct roles');
    check($v[0] === 'admin', 'order (1)');
    check($v[1] === 'user', 'order (2)');
    check($v[2] === 'guest', 'order (3)');

    $q = new Doc();
    $q->setStr('role', 'admin');
    eq(count($c->distinct('role', $q)), 1, 'filtered distinct');
}

function test_agg_group_by(): void
{
    $db = Database::memory();
    $c = $db->collection('t');
    $rows = [['eng', 100], ['eng', 200], ['sales', 50], ['eng', 300]];
    foreach ($rows as [$dept, $salary]) {
        $d = new Doc();
        $d->setStr('dept', $dept);
        $d->setInt('salary', $salary);
        $c->insert($d);
    }

    $o = new GroupOpts();
    $o->withCount = true;
    $o->avgField = 'salary';
    $o->sumField = 'salary';
    $o->minField = 'salary';
    $o->maxField = 'salary';
    $g = $c->groupBy('dept', null, $o);
    eq(count($g), 2, 'two groups');

    $eng = $g[0];
    check($eng->getStr('dept') === 'eng', 'eng first');
    eq($eng->getInt('count'), 3, 'eng count');
    eq($eng->getInt('sum_salary'), 600, 'sum stays int');
    eq($eng->getInt('min_salary'), 100, 'min');
    eq($eng->getInt('max_salary'), 300, 'max');
    eqD($eng->getDbl('avg_salary'), 200.0, 'avg');

    $sales = $g[1];
    check($sales->getStr('dept') === 'sales', 'sales 2nd');
    eq($sales->getInt('count'), 1, 'sales count');

    /* no opts -> key-only rows */
    $g2 = $c->groupBy('dept');
    eq(count($g2), 2, 'key-only groups');
    eq($g2[0]->fieldCount(), 1, 'single field row');

    $q = new Doc();
    $q->setStr('dept', 'sales');
    eq(count($c->groupBy('dept', $q, $o)), 1, 'filtered group');
}

function test_agg_aliases(): void
{
    $db = Database::memory();
    $c = $db->collection('t');
    for ($i = 0; $i < 3; $i++) {
        $d = new Doc();
        $d->setInt('n', $i);
        $c->insert($d);
    }

    $q = new Doc();
    $q->setInt('n', 1);
    eq(count($c->search($q)), 1, 'search matches');

    $list = $c->toList();
    eq(count($list), 3, 'toList size');
    $list[0]->setInt('n', 99);
    eq($c->get(1)->getInt('n'), 0, 'original untouched (clone)');

    $a = new Doc();
    $a->setInt('n', 7);
    $b = new Doc();
    $b->setInt('n', 8);
    eq(count($c->fromList([$a, $b])), 2, 'fromList inserts');
    eq($c->count(), 5, 'count after fromList');

    eq($c->truncate(), 1, 'truncate removes');
    eq($c->count(), 0, 'empty after truncate');
    eq($c->truncate(), 0, 'truncate on empty = 0');
}
