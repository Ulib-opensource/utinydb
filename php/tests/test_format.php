<?php
declare(strict_types=1);

use UtinyDB\Database;
use UtinyDB\Doc;
use UtinyDB\ValType;

/** File format: atomic writes, _meta policy, _id policy, cross-language fixtures. */

function test_atomic_no_tmp_left(): void
{
    $path = ut_tmp('atomic.json');
    $tmp = $path . '.tmp';
    ut_delete($path, $tmp);
    $db = Database::open($path);
    $d = new Doc();
    $d->setStr('v', 'x');
    $db->collection('c')->insert($d);
    check($db->save(), 'save ok');
    check(!is_file($tmp), 'no .tmp left behind');
    check(is_file($path), 'target file exists');
    $db->close();
    ut_delete($path);
}

function test_meta_not_a_collection(): void
{
    $path = ut_tmp('meta.json');
    ut_delete($path);
    file_put_contents($path, '{"_meta":{"version":1}}');
    $db = Database::open($path);
    notNull($db, 'open ok');
    eq($db->collectionCount(), 0, '_meta is not a collection');
    $db->close();
    ut_delete($path);
}

function test_newer_version_rejected(): void
{
    $path = ut_tmp('ver.json');
    ut_delete($path);
    file_put_contents($path, '{"_meta":{"version":2},"c":[{"_id":1}]}');
    $db = Database::open($path);
    notNull($db, 'open returns a db');
    eq($db->collectionCount(), 0, 'newer version -> empty (documented)');
    $db->close();

    // reload with the newer version also fails
    file_put_contents($path, '{"_meta":{"version":2}}');
    $db2 = Database::open($path);
    check(!$db2->reload(), 'reload newer version -> false');
    $db2->close();
    ut_delete($path);
}

function test_duplicate_id_rejected(): void
{
    $path = ut_tmp('dup.json');
    ut_delete($path);
    file_put_contents($path, '{"_meta":{"version":1},"c":'
        . '[{"_id":1,"a":1},{"_id":1,"b":2}]}');
    $db = Database::open($path);
    notNull($db, 'open ok');
    eq($db->collectionCount(), 0, 'duplicate _id -> empty');
    $db->close();
    ut_delete($path);
}

function test_bad_id_rejected(): void
{
    $path = ut_tmp('badid.json');
    ut_delete($path);

    // _id must be an int
    file_put_contents($path, '{"_meta":{"version":1},"c":[{"_id":"x"}]}');
    $db = Database::open($path);
    eq($db->collectionCount(), 0, 'string _id -> empty');
    $db->close();

    // _id must be >= 1
    file_put_contents($path, '{"_meta":{"version":1},"c":[{"_id":0}]}');
    $db2 = Database::open($path);
    eq($db2->collectionCount(), 0, '_id 0 -> empty');
    $db2->close();

    file_put_contents($path, '{"_meta":{"version":1},"c":[{"_id":-3}]}');
    $db3 = Database::open($path);
    eq($db3->collectionCount(), 0, 'negative _id -> empty');
    $db3->close();
    ut_delete($path);
}

function test_missing_id_repaired(): void
{
    $path = ut_tmp('repair.json');
    ut_delete($path);
    file_put_contents($path, '{"_meta":{"version":1},"c":[{"a":1},{"a":2}]}');
    $db = Database::open($path);
    notNull($db, 'open ok');
    eq($db->collection('c')->count(), 2, 'both docs loaded');
    eq($db->collection('c')->get(1)->getId(), 1, 'first repaired id 1');
    eq($db->collection('c')->get(2)->getId(), 2, 'second repaired id 2');
    eq($db->collection('c')->get(2)->getInt('_id'), 2, '_id field written');
    // next insert continues after the repaired ids
    $d = new Doc();
    $d->setStr('a', '3');
    $ins = $db->collection('c')->insert($d);
    eq($ins->getId(), 3, 'auto-increment continues');
    $db->close();
    ut_delete($path);
}

function test_reserved_name_throws(): void
{
    $db = Database::memory();
    $ex = throws(fn () => $db->collection('_meta'));
    eq($ex, 'InvalidArgumentException', 'collection("_meta") throws');
    $ex = throws(fn () => $db->collection(''));
    eq($ex, 'InvalidArgumentException', 'collection("") throws');
}

function test_insert_ignores_user_id(): void
{
    $db = Database::memory();
    $d = new Doc();
    $d->setStr('name', 'x');
    $d->setInt('_id', 999);   // user-supplied id on a fresh doc
    $stored = $db->collection('c')->insert($d);
    eq($stored->getId(), 1, 'auto id wins');
    eq($stored->getInt('_id'), 1, '_id field is the auto id');
    // and a second insert cannot collide with 999
    $stored2 = $db->collection('c')->insert(new Doc());
    eq($stored2->getId(), 2, 'ids keep counting from 1');
}

function test_update_cannot_change_id(): void
{
    $db = Database::memory();
    $db->collection('c')->insert(new Doc());
    $patch = new Doc();
    $patch->setInt('_id', 42);
    $patch->setStr('v', 'hello');
    $db->collection('c')->updateById(1, $patch);
    eq($db->collection('c')->get(1)->getId(), 1, 'id unchanged');
    eq($db->collection('c')->get(1)->getInt('_id'), 1, '_id field unchanged');
    eq($db->collection('c')->get(1)->getStr('v'), 'hello', 'other fields applied');
}

function test_cross_language_fixtures(): void
{
    // The same files must load in Python, C, C++, Java and PHP.
    $basic = dirname(__DIR__, 2) . '/c/tests/fixtures/v1_basic.json';
    if (!is_file($basic)) {
        check(false, 'C fixture missing: ' . $basic);
        return;
    }
    {
        $db = Database::open($basic);
        notNull($db, 'open v1_basic');
        eq($db->collectionCount(), 2, 'users + logs');
        eq($db->collection('users')->count(), 2, 'two users');
        eq($db->collection('users')->get(1)->getStr('name'), 'Alice', 'Alice');
        eq($db->collection('users')->get(1)->getInt('age'), 30, 'Alice age (int)');
        eq($db->collection('users')->get(2)->getType('age'), ValType::Double, 'Bob age is a double');
        eqD($db->collection('users')->get(2)->getDbl('age'), 25.5, 'Bob age 25.5');
        check($db->collection('users')->get(1)->getBool('active'), 'Alice active');
        check(!$db->collection('users')->get(2)->getBool('active'), 'Bob inactive');
        eq($db->collection('logs')->count(), 0, 'empty collection kept');
        $db->close();
    }
    {
        // legacy file without _meta: accepted, version defaults to 1
        $legacy = dirname(__DIR__, 2) . '/c/tests/fixtures/v1_legacy.json';
        $db = Database::open($legacy);
        notNull($db, 'open legacy (no _meta)');
        eq($db->collection('users')->count(), 1, 'legacy user loaded');
        eq($db->collection('users')->get(1)->getStr('name'), 'Legacy', 'legacy name');
        $db->close();
    }
    {
        // unicode escapes incl. a surrogate pair + control chars
        $uni = dirname(__DIR__, 2) . '/c/tests/fixtures/v1_unicode.json';
        $db = Database::open($uni);
        notNull($db, 'open unicode');
        $d = $db->collection('i18n')->get(1);
        eq($d->getStr('greeting'), "café ✓ 🌍", 'unicode greeting');
        eq($d->getStr('escaped'), 'Aé€', 'escaped string');
        eq(strlen($d->getStr('ctrl')), 3, 'control char kept');
        eq(ord($d->getStr('ctrl')[1]), 1, 'u0001 decoded');
        $db->close();
    }
}

function test_write_format_roundtrip(): void
{
    // what we write must be readable by the other implementations:
    // _meta first, version 1, flat scalar values, _id on every doc
    $path = ut_tmp('fmt_rt.json');
    ut_delete($path);
    $db = Database::open($path);
    $d = new Doc();
    $d->setStr('name', 'Alice');
    $d->setInt('age', 30);
    $d->setDbl('score', 4.5);
    $d->setBool('ok', true);
    $d->setNull('note');
    $db->collection('users')->insert($d);
    $db->collection('empty');
    check($db->save(), 'save');
    $db->close();

    $json = ut_read($path);
    $iMeta = strpos($json, '"_meta"');
    $iUsers = strpos($json, '"users"');
    $iEmpty = strpos($json, '"empty"');
    check($iMeta !== false && $iUsers !== false && $iMeta < $iUsers, '_meta written first');
    check($iUsers !== false && $iEmpty !== false && $iUsers < $iEmpty, 'collections after _meta');
    check(str_contains($json, '"version": 1'), 'version 1');
    check(str_contains($json, '"_id": 1'), '_id present');

    $db = Database::open($path);
    $back = $db->collection('users')->get(1);
    eq($back->getStr('name'), 'Alice', 'name roundtrip');
    eq($back->getInt('age'), 30, 'int roundtrip');
    eqD($back->getDbl('score'), 4.5, 'double roundtrip');
    check($back->getBool('ok'), 'bool roundtrip');
    check($back->has('note'), 'null roundtrip');
    $db->close();
    ut_delete($path);
}
