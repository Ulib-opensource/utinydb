<?php
declare(strict_types=1);

use UtinyDB\Collection;
use UtinyDB\Database;
use UtinyDB\Doc;
use UtinyDB\FindOptions;

/** CRUD, comparisons and sort/limit tests. */

function test_insert_simple(): void
{
    $db = Database::memory();
    $users = $db->collection('users');
    $d = new Doc();
    $d->setStr('name', 'Alice');
    $inserted = $users->insert($d);
    eq($users->count(), 1, 'count after insert');
    eq($inserted->getId(), 1, 'assigned id');
    eq($inserted->getInt('_id'), 1, '_id field set');
    eq($d->getId(), -1, 'caller doc untouched');
}

function test_insert_auto_id(): void
{
    $db = Database::memory();
    $users = $db->collection('users');
    $a = new Doc();
    $a->setStr('name', 'A');
    $b = new Doc();
    $b->setStr('name', 'B');
    $ia = $users->insert($a);
    $ib = $users->insert($b);
    eq($ia->getId(), 1, 'first id 1');
    eq($ib->getId(), 2, 'second id 2');
    eq($users->get(1)->getInt('_id'), 1, 'field _id 1');
    eq($users->get(2)->getInt('_id'), 2, 'field _id 2');
}

function test_insert_many(): void
{
    $db = Database::memory();
    $users = $db->collection('users');
    $docs = [];
    for ($i = 0; $i < 3; $i++) {
        $d = new Doc();
        $d->setInt('i', $i);
        $docs[] = $d;
    }
    // insertMany returns the created ids
    $ids = $users->insertMany($docs);
    eq(count($ids), 3, 'inserted 3');
    eq($ids[0], 1, 'first id is 1');
    eq($ids[2], 3, 'third id is 3');
    eq($users->count(), 3, 'count is 3');
}

function test_find_all(): void
{
    $db = Database::memory();
    $users = $db->collection('users');
    $d1 = new Doc();
    $d1->setStr('name', 'A');
    $users->insert($d1);
    $users->insert(new Doc());
    eq(count($users->findAll()), 2, 'find_all');
    eq($users->count(), 2, 'count');
}

function test_find_by_field(): void
{
    $db = Database::memory();
    $users = $db->collection('users');
    $a = new Doc();
    $a->setStr('name', 'Alice');
    $b = new Doc();
    $b->setStr('name', 'Bob');
    $users->insert($a);
    $users->insert($b);

    $q = new Doc();
    $q->setStr('name', 'Alice');
    $found = $users->find($q);
    eq(count($found), 1, 'one match');
    eq($found[0]->getStr('name'), 'Alice', 'matched doc');

    $q2 = new Doc();
    $q2->setStr('name', 'Nobody');
    eq(count($users->find($q2)), 0, 'no match');
    eq(count($users->find(new Doc())), 2, 'empty query matches all');
}

function test_find_one(): void
{
    $db = Database::memory();
    $users = $db->collection('users');
    $a = new Doc();
    $a->setStr('name', 'Alice');
    $users->insert($a);
    $q = new Doc();
    $q->setStr('name', 'Alice');
    notNull($users->findOne($q), 'findOne hit');
    $q2 = new Doc();
    $q2->setStr('name', 'Zed');
    isNull($users->findOne($q2), 'findOne miss');
    check($users->exists(new Doc()), 'exists with empty query');
}

function test_get_by_id(): void
{
    $db = Database::memory();
    $users = $db->collection('users');
    $d = new Doc();
    $d->setStr('name', 'Alice');
    $users->insert($d);
    notNull($users->get(1), 'get existing');
    isNull($users->get(42), 'get missing');
    check($users->existsId(1), 'existsId existing');
    check(!$users->existsId(42), 'existsId missing');
    check(!$users->existsId(-1), 'existsId negative');
}

function test_update(): void
{
    $db = Database::memory();
    $users = $db->collection('users');
    $a = new Doc();
    $a->setStr('name', 'Alice');
    $a->setInt('age', 30);
    $users->insert($a);

    $q = new Doc();
    $q->setStr('name', 'Alice');
    $patch = new Doc();
    $patch->setInt('age', 31);
    $n = $users->update($q, $patch);
    eq($n, 1, 'one updated');
    eq($users->get(1)->getInt('age'), 31, 'value merged');
    eq($users->get(1)->getStr('name'), 'Alice', 'other fields kept');

    $q2 = new Doc();
    $q2->setStr('name', 'Zed');
    eq($users->update($q2, $patch), 0, 'no match -> 0');
}

function test_update_by_id(): void
{
    $db = Database::memory();
    $users = $db->collection('users');
    $a = new Doc();
    $a->setStr('name', 'Alice');
    $users->insert($a);

    $patch = new Doc();
    $patch->setStr('name', 'Bob');
    check($users->updateById(1, $patch), 'updateById existing -> true');
    eq($users->get(1)->getStr('name'), 'Bob', 'renamed');
    check(!$users->updateById(99, $patch), 'updateById missing -> false');
}

function test_delete(): void
{
    $db = Database::memory();
    $users = $db->collection('users');
    for ($i = 0; $i < 3; $i++) {
        $d = new Doc();
        $d->setInt('i', $i);
        $users->insert($d);
    }
    $q = new Doc();
    $q->setInt('i', 0);
    eq($users->remove($q), 1, 'remove one');
    eq($users->count(), 2, 'two left');
    eq($users->remove(new Doc()), 2, 'remove all (empty query)');
    eq($users->count(), 0, 'empty now');
}

function test_delete_by_id(): void
{
    $db = Database::memory();
    $users = $db->collection('users');
    $d = new Doc();
    $d->setStr('name', 'Alice');
    $users->insert($d);
    check($users->removeById(1), 'removeById existing -> true');
    eq($users->count(), 0, 'removed');
    check(!$users->removeById(1), 'removeById missing -> false');
    check(!$users->removeById(42), 'removeById other missing -> false');
}

function test_clear(): void
{
    $db = Database::memory();
    $users = $db->collection('users');
    $users->insert(new Doc());
    $users->insert(new Doc());
    $users->clear();
    eq($users->count(), 0, 'cleared');
    $users->clear();   // idempotent
    eq($users->count(), 0, 'clear twice');
}

function test_drop(): void
{
    $db = Database::memory();
    $db->collection('users');
    eq($db->collectionCount(), 1, 'one collection');
    $db->drop('users');
    eq($db->collectionCount(), 0, 'dropped');
    $db->drop('nope');   // no-op, no throw
    eq($db->collectionCount(), 0, 'drop missing is a no-op');
}

function test_comparators(): void
{
    $db = Database::memory();
    $scores = $db->collection('scores');
    $d1 = new Doc();
    $d1->setStr('who', 'a');
    $d1->setInt('score', 5);
    $d2 = new Doc();
    $d2->setStr('who', 'b');
    $d2->setDbl('score', 7.5);
    $d3 = new Doc();
    $d3->setStr('who', 'c');
    $d3->setInt('score', 12);
    $d4 = new Doc();
    $d4->setStr('who', 'd');               // no score field
    $d5 = new Doc();
    $d5->setStr('who', 'e');
    $d5->setStr('score', 'high');          // wrong type
    $d6 = new Doc();
    $d6->setStr('who', 'f');
    $d6->setBool('score', true);           // bool is not numeric
    foreach ([$d1, $d2, $d3, $d4, $d5, $d6] as $d) {
        $scores->insert($d);
    }

    // numeric ops match int AND float, ignore missing / wrong types
    eq(count($scores->findGt('score', 7.5)), 1, 'gt 7.5 -> only 12');
    eq(count($scores->findGt('score', 5.0)), 2, 'gt 5 -> 7.5 and 12');
    eq(count($scores->findGte('score', 7.5)), 2, 'gte 7.5');
    eq(count($scores->findLt('score', 6.0)), 1, 'lt 6 -> only 5');
    eq(count($scores->findLte('score', 7.5)), 2, 'lte 7.5');
    eq(count($scores->findGt('score', 100.0)), 0, 'gt 100 -> none');

    // string contains
    $strings = $db->collection('strings');
    $q = new Doc();
    $q->setStr('name', 'hello world');
    $strings->insert($q);
    eq(count($strings->findContains('name', 'lo wo')), 1, 'contains hit');
    eq(count($strings->findContains('name', 'zzz')), 0, 'contains miss');

    // findHas: field present regardless of type
    eq(count($scores->findHas('score')), 5, 'has score (5 with field)');
    eq(count($scores->findHas('missing')), 0, 'has missing');
}

function test_find_options(): void
{
    $db = Database::memory();
    $items = $db->collection('items');
    for ($i = 0; $i < 10; $i++) {
        $d = new Doc();
        $d->setStr('name', 'n' . $i);
        $d->setInt('rank', 9 - $i);   // reversed order on purpose
        $items->insert($d);
    }

    // sort ascending by rank
    $opts = (new FindOptions())->sortBy('rank');
    $all = $items->find(new Doc(), $opts);
    eq(count($all), 10, 'sort keeps all');
    $prev = -1;
    $sorted = true;
    foreach ($all as $d) {
        if ($d->getInt('rank') < $prev) {
            $sorted = false;
        }
        $prev = $d->getInt('rank');
    }
    check($sorted, 'ascending order');

    // sort descending + limit
    $o1 = (new FindOptions())->sortBy('rank')->sortDesc(true)->limit(3);
    $top3 = $items->find(new Doc(), $o1);
    eq(count($top3), 3, 'limit applied');
    eq($top3[0]->getInt('rank'), 9, 'desc first is max rank');
    eq($top3[2]->getInt('rank'), 7, 'desc third');

    // offset + limit
    $o2 = (new FindOptions())->sortBy('rank')->offset(2)->limit(4);
    $page = $items->find(new Doc(), $o2);
    eq(count($page), 4, 'page size');
    eq($page[0]->getInt('rank'), 2, 'offset skipped 2');

    // no sort = insertion order preserved
    $o3 = (new FindOptions())->limit(2);
    $first2 = $items->find(new Doc(), $o3);
    eq($first2[0]->getStr('name'), 'n0', 'insertion order');
    eq($first2[1]->getStr('name'), 'n1', 'insertion order 2');

    // offset beyond end
    $o4 = (new FindOptions())->offset(100);
    eq(count($items->find(new Doc(), $o4)), 0, 'offset beyond end');

    // deterministic tiebreak on equal sort keys (by _id)
    $dupes = $db->collection('dupes');
    for ($i = 0; $i < 3; $i++) {
        $d = new Doc();
        $d->setInt('k', 1);
        $dupes->insert($d);
    }
    $o5 = (new FindOptions())->sortBy('k');
    $tied = $dupes->find(new Doc(), $o5);
    eq($tied[0]->getId(), 1, 'tiebreak first _id');
    eq($tied[1]->getId(), 2, 'tiebreak second _id');
    eq($tied[2]->getId(), 3, 'tiebreak third _id');
}
