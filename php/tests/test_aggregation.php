<?php
declare(strict_types=1);

use UtinyDB\Collection;
use UtinyDB\Database;
use UtinyDB\Doc;

/** count / exists / min / max / avg / sum. */

function seeded_collection(): Collection
{
    $db = Database::memory();
    $c = $db->collection('nums');
    foreach ([5, 15, 10] as $v) {
        $d = new Doc();
        $d->setInt('v', $v);
        $c->insert($d);
    }
    $f = new Doc();
    $f->setDbl('v', 20.0);
    $c->insert($f);   // floats count too
    $x = new Doc();
    $x->setStr('v', 'nope');
    $c->insert($x);   // wrong type ignored by aggregations
    return $c;
}

function test_count(): void
{
    $c = seeded_collection();
    eq($c->count(), 5, 'count all docs');
}

function test_exists(): void
{
    $c = seeded_collection();
    $q = new Doc();
    $q->setInt('v', 15);
    check($c->exists($q), 'exists match');
    $q2 = new Doc();
    $q2->setInt('v', 999);
    check(!$c->exists($q2), 'exists no match');
}

function test_min_max(): void
{
    $c = seeded_collection();
    eq($c->minInt('v'), 5, 'min int');
    eq($c->maxInt('v'), 20, 'max includes float 20.0');
    eq($c->minInt('missing'), 0, 'min missing -> 0');
    eq($c->maxInt('missing'), 0, 'max missing -> 0');
}

function test_avg(): void
{
    $c = seeded_collection();
    // 5 + 15 + 10 + 20 = 50 / 4 = 12.5 (string field skipped)
    eqD($c->avg('v'), 12.5, 'avg numeric fields');
    eqD($c->avg('missing'), 0.0, 'avg missing -> 0');
}

function test_sum(): void
{
    $c = seeded_collection();
    eq($c->sumInt('v'), 50, 'sum numeric fields');
    eq($c->sumInt('missing'), 0, 'sum missing -> 0');
}
