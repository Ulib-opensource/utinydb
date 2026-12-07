<?php
declare(strict_types=1);

use UtinyDB\Collection;
use UtinyDB\Database;
use UtinyDB\Doc;

/** Error policy, name validation, bool statuses, _id immutability. */

function test_valid_collection_names(): void
{
    check(Database::validName('users'), 'simple name ok');
    check(Database::validName('_x9-Ab'), 'charset ok');
    check(Database::validName('_'), 'underscore ok');
    check(!Database::validName(''), 'empty rejected');
    check(!Database::validName(null), 'null rejected');
    check(!Database::validName('_meta'), '_meta reserved');
    check(!Database::validName('9lives'), 'must not start with digit');
    check(!Database::validName('a b'), 'space rejected');
    check(!Database::validName('a"b'), 'quote rejected');
    check(!Database::validName('a.b'), 'dot rejected');
    check(!Database::validName(str_repeat('x', 65)), 'too long rejected');
    check(Database::validName(str_repeat('x', 64)), '64 chars ok');

    $db = Database::memory();
    $ex = throws(fn () => $db->collection('bad name'));
    eq($ex, 'InvalidArgumentException', 'invalid name throws InvalidArgumentException');
    $ex = throws(fn () => $db->collection('_meta'));
    eq($ex, 'InvalidArgumentException', '_meta throws InvalidArgumentException');
    eq($db->collectionCount(), 0, 'failed creates leave nothing behind');
}

function test_collection_access(): void
{
    $db = Database::memory();
    $d = new Doc();
    $d->setStr('name', 'Alice');
    $db->collection('users')->insert($d);

    // read access that never creates
    $users = $db->requireCollection('users');
    eq($users->count(), 1, 'requireCollection works');
    isNull($db->findCollection('missing'), 'findCollection missing');
    notNull($db->findCollection('users'), 'findCollection found');

    $ex = throws(fn () => $db->requireCollection('missing'));
    eq($ex, 'OutOfBoundsException', 'requireCollection on missing throws OutOfBoundsException');

    // creating via collection() must not disturb existing data
    $db->collection('users');
    eq($db->collectionCount(), 1, 'same collection, no duplicate');
    eq($db->collection('users')->count(), 1, 'data intact');
}

function test_bool_status(): void
{
    $db = Database::memory();
    $users = $db->collection('users');
    $d = new Doc();
    $d->setStr('name', 'Alice');
    $users->insert($d);

    check($users->updateById(1, new Doc()), 'updateById existing -> true');
    check(!$users->updateById(99, new Doc()), 'updateById missing -> false');
    check($users->removeById(1), 'removeById existing -> true');
    check(!$users->removeById(1), 'removeById missing -> false');
    eq($users->count(), 0, 'doc actually removed');
}

function test_id_immutable(): void
{
    // a fresh doc (no real id yet): _id still behaves like a normal field
    $fresh = new Doc();
    $fresh->setInt('_id', 7);
    $fresh->removeField('_id');
    check(!$fresh->has('_id'), 'fresh doc can drop _id field');

    $db = Database::memory();
    $users = $db->collection('users');
    $user = new Doc();
    $user->setStr('name', 'Alice');
    $user->setInt('_id', 999);          // user-supplied _id: overwritten on insert
    $stored = $users->insert($user);
    eq($stored->getId(), 1, 'insert assigns id 1');
    eq($stored->getInt('_id'), 1, 'user _id not applied on insert');

    // update() never applies "_id" from data
    $patch = new Doc();
    $patch->setInt('_id', 55);
    $patch->setStr('name', 'Bob');
    $users->updateById(1, $patch);
    eq($users->get(1)->getInt('_id'), 1, 'update skips _id');
    eq($users->get(1)->getId(), 1, 'update keeps id');

    // set*/removeField on a stored doc are ignored
    $storedPtr = $users->get(1);
    $storedPtr->setInt('_id', 42);
    $storedPtr->setStr('_id', 'nope');
    eq($storedPtr->getInt('_id'), 1, "set*(_id) ignored on stored doc");
    $storedPtr->removeField('_id');
    check($storedPtr->has('_id'), 'removeField(_id) ignored on stored doc');
}

function test_exists_id(): void
{
    $db = Database::memory();
    $users = $db->collection('users');
    $d = new Doc();
    $d->setStr('name', 'Alice');
    $users->insert($d);

    check($users->existsId(1), 'existing id');
    check(!$users->existsId(42), 'missing id');
    check(!$users->existsId(-1), 'negative id');
}

function test_mutation_handles(): void
{
    // Documented escape hatch: mutating a live handle bypasses update()
    // (no auto-save triggered) — the read-only API is requireCollection
    // + not calling setters.
    $db = Database::memory();
    $users = $db->collection('users');
    $d = new Doc();
    $d->setStr('name', 'Alice');
    $users->insert($d);

    $live = $users->get(1);
    $live->setInt('age', 30);           // direct write (documented escape hatch)
    eq($users->get(1)->getInt('age'), 30, 'live handle is writable');

    $patch = new Doc();
    $patch->setInt('age', 31);
    $users->updateById(1, $patch);
    eq($users->get(1)->getInt('age'), 31, 'update merged over direct write');
    eq($users->get(1)->getStr('name'), 'Alice', 'other fields kept');
}

function test_auto_save_toggles(): void
{
    $db = Database::memory();
    check(!$db->isAutoSave(), 'memory db has auto-save off');
    check(!$db->isDirty(), 'clean initially');
    $db->collection('c')->insert(new Doc());
    check($db->isDirty(), 'memory insert marks dirty');
    check($db->save(), 'memory save is a no-op true');
    check(!$db->isDirty(), 'save clears dirty');
    eq($db->path(), '', 'memory path is empty');
    check($db->lastSaveOk(), 'memory lastSaveOk');
}
