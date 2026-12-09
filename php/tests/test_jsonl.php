<?php
declare(strict_types=1);

/**
 * JSONL roundtrip + Database::importFrom
 * (python to_jsonl / from_jsonl / import_from parity).
 */

use UtinyDB\Collection;
use UtinyDB\Database;
use UtinyDB\Doc;

function jsonl_write_text(string $path, string $text): void
{
    file_put_contents($path, $text);
}

function jsonl_count_lines(string $path): int
{
    $all = file_get_contents($path);
    if ($all === false) {
        return -1;
    }
    $lines = substr_count($all, "\n");
    if ($all !== '' && !str_ends_with($all, "\n")) {
        $lines++;
    }
    return $lines;
}

function test_jsonl_roundtrip(): void
{
    $db = Database::memory();
    $col = $db->collection('users');

    $a = new Doc();
    $a->setInt('age', 33);
    $a->setStr('name', 'alice');
    $a->setValue('meta', ['visits' => 7]);
    $col->insert($a);
    $b = new Doc();
    $b->setBool('active', true);
    $col->insert($b);

    $path = 'tmp_jsonl_roundtrip.jsonl';
    check($col->toJsonl($path), 'toJsonl');
    eq(jsonl_count_lines($path), 2, 'one line per doc');

    $col->clear();
    eq($col->docCount(), 0, 'cleared');

    $n = $col->fromJsonl($path, 'merge', true);
    eq($n, 2, '2 rows processed');
    eq($col->docCount(), 2, 'docs restored');
    eq($col->peekNextId(), 3, 'nextId follows restored ids');

    $got = $col->get(1);
    check($got !== null, 'id 1 present');
    if ($got !== null) {
        eq($got->getInt('age'), 33, 'age kept');
        eq($got->getStr('name'), 'alice', 'name kept');
        $meta = $got->fields()['meta'] ?? null;
        check(is_array($meta) && ($meta['visits'] ?? null) === 7,
            'nested value kept');
    }
    $got2 = $col->get(2);
    check($got2 !== null && $got2->getBool('active'), 'id 2 kept');

    unlink($path);
}

function test_jsonl_modes(): void
{
    $path = 'tmp_jsonl_modes.jsonl';
    jsonl_write_text($path, "{\"_id\": 1, \"x\": 10}\n"
        . "{\"_id\": 2, \"x\": 20}\n");

    $db = Database::memory();
    $col = $db->collection('t');
    $seed = new Doc();
    $seed->setInt('x', 999);
    $col->insert($seed);                     // gets _id 1
    check($col->get(1) !== null, 'seed has id 1');

    // merge: existing id 1 kept, missing id 2 inserted
    $n = $col->fromJsonl($path, 'merge', true);
    eq($n, 2, 'merge processes both rows');
    eq($col->docCount(), 2, 'merge keeps existing + inserts new');
    eq($col->get(1)->getInt('x'), 999, 'merge keeps x');
    eq($col->get(2)->getInt('x'), 20, 'merge inserts missing id');

    // upsert: id 1 updated in place
    $n = $col->fromJsonl($path, 'upsert', true);
    eq($n, 2, 'upsert processes both rows');
    eq($col->docCount(), 2, 'upsert does not duplicate');
    eq($col->get(1)->getInt('x'), 10, 'upsert updates');
    eq($col->get(2)->getInt('x'), 20, 'upsert keeps id 2');

    // replace: clears first
    $extra = new Doc();
    $extra->setInt('x', 12345);
    $col->insert($extra);
    eq($col->docCount(), 3, 'extra doc added');
    $n = $col->fromJsonl($path, 'replace', true);
    eq($n, 2, 'replace processes rows');
    eq($col->docCount(), 2, 'replace cleared target');
    eq($col->get(1)->getInt('x'), 10, 'replace reloaded rows');

    // invalid mode
    $n = $col->fromJsonl($path, 'bogus', true);
    eq($n, -1, 'invalid mode rejected');

    unlink($path);
}

function test_jsonl_errors(): void
{
    $db = Database::memory();
    $col = $db->collection('t');

    $n = $col->fromJsonl('tmp_jsonl_does_not_exist.jsonl',
        'merge', true);
    eq($n, -1, 'missing file rejected');

    $bad = 'tmp_jsonl_bad.jsonl';
    jsonl_write_text($bad, "{\"_id\": 1, \"ok\": true}\n{not json}\n");
    $n = $col->fromJsonl($bad, 'merge', true);
    eq($n, -1, 'bad line rejected');
    eq($col->docCount(), 0, 'atomic: nothing applied');
    unlink($bad);

    $arr = 'tmp_jsonl_arr.jsonl';
    jsonl_write_text($arr, "[1, 2, 3]\n");
    $n = $col->fromJsonl($arr, 'merge', true);
    eq($n, -1, 'array line rejected');
    unlink($arr);

    $blank = 'tmp_jsonl_blank.jsonl';
    jsonl_write_text($blank, "\n\n{\"_id\": 5, \"v\": 1}\n\n  \n");
    $n = $col->fromJsonl($blank, 'merge', true);
    eq($n, 1, 'blank lines skipped');
    eq($col->docCount(), 1, 'row imported');
    check($col->get(5) !== null, 'given id 5 kept');
    unlink($blank);
}

function test_jsonl_preserve_id(): void
{
    $db = Database::memory();
    $col = $db->collection('t');

    $path = 'tmp_jsonl_ids.jsonl';
    jsonl_write_text($path, "{\"_id\": 42, \"v\": \"kept\"}\n"
        . "{\"_id\": 0, \"v\": \"auto\"}\n"
        . "{\"v\": \"none\"}\n");

    $n = $col->fromJsonl($path, 'merge', true);
    eq($n, 3, '3 rows processed');
    eq($col->docCount(), 3, '3 docs');
    check($col->get(42) !== null, 'given id 42 kept');
    // rows 2 and 3 have no valid id -> auto 43, 44 then next = 45
    check($col->get(1) === null, 'no doc with id 1');
    eq($col->get(44)->getId(), 44, 'auto ids continue past 42');
    eq($col->peekNextId(), 45, 'nextId past every used id');

    $fresh = new Doc();
    $fresh->setStr('v', 'fresh');
    $col->insert($fresh);
    eq($col->get(45)->getId(), 45, 'auto id follows 44');

    // preserve_id = false regenerates every id
    $col2 = $db->collection('t2');
    $n = $col2->fromJsonl($path, 'merge', false);
    eq($n, 3, '3 rows (no preserve)');
    check($col2->get(42) === null, 'given id ignored');
    eq($col2->get(1)->getId(), 1, 'auto id 1');
    eq($col2->get(3)->getId(), 3, 'auto id 3');

    unlink($path);
}

function test_import_from(): void
{
    // build the incoming file with two tables
    $path = 'tmp_import_from.json';
    if (file_exists($path)) {
        unlink($path);
    }
    $src = Database::open($path);
    $users = $src->collection('users');
    $u1 = new Doc();
    $u1->setInt('age', 30);
    $u1->setStr('name', 'new-alice');
    $users->insert($u1);
    $u2 = new Doc();
    $u2->setInt('age', 40);
    $users->insert($u2);
    $logs = $src->collection('logs');
    $lg = new Doc();
    $lg->setStr('event', 'open');
    $logs->insert($lg);
    check($src->save(), 'save source db');
    $src->close();

    $db = Database::memory();
    $local = $db->collection('keepme');
    $users = $db->collection('users');
    $old = new Doc();
    $old->setInt('age', 1);               // _id 1, survives merge
    $users->insert($old);
    $extra = new Doc();
    $extra->setStr('k', 'v');
    $local->insert($extra);

    // --- merge ---
    check($db->importFrom($path, 'merge'), 'import merge');
    eq($users->docCount(), 2, 'merge added missing row');
    eq($users->get(1)->getInt('age'), 1, 'merge keeps existing');
    eq($users->get(2)->getInt('age'), 40, 'merge inserts new');
    eq($local->docCount(), 1, 'unrelated table untouched');
    eq($db->collection('logs')->docCount(), 1, 'new table created');

    // --- upsert ---
    check($db->importFrom($path, 'upsert'), 'import upsert');
    eq($users->get(1)->getInt('age'), 30, 'upsert updates existing');
    eq($users->docCount(), 2, 'upsert does not duplicate');
    eq($local->docCount(), 1, 'keepme still untouched');

    // --- replace: local tables are gone (drop invalidates the
    //     references -> re-fetch through collection()) ---
    check($db->importFrom($path, 'replace'), 'import replace');
    $keep2 = $db->collection('keepme');
    $users2 = $db->collection('users');
    $logs2 = $db->collection('logs');
    eq($keep2->docCount(), 0, 'replace clears unrelated tables');
    eq($users2->docCount(), 2, 'replace loads exactly source');
    eq($logs2->docCount(), 1, 'logs reloaded');
    eq($users2->get(1)->getInt('age'), 30, 'replace loaded fresh rows');

    // --- errors ---
    check(!$db->importFrom('tmp_import_missing.json', 'merge'),
        'missing file rejected');
    check(!$db->importFrom($path, 'bogus'), 'invalid mode rejected');
    $bad = 'tmp_import_bad.json';
    jsonl_write_text($bad, '{ not json');
    check(!$db->importFrom($bad, 'merge'), 'bad file rejected');
    unlink($bad);

    unlink($path);
}
