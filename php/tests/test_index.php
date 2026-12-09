<?php
declare(strict_types=1);

use UtinyDB\Collection;
use UtinyDB\ConstraintError;
use UtinyDB\Database;
use UtinyDB\Doc;
use UtinyDB\Index;
use UtinyDB\UniqueError;

/**
 * Index management + persistence — exact port of c/tests/test_index.c
 * (python test_index.py, TestUniqueConstraint, nested-field + _meta).
 */

/** Two docs: Alice / Bob with unique emails (C seed_db). */
function idx_seed(): Database
{
    $db = Database::memory();
    $users = $db->collection('users');
    $a = new Doc();
    $a->setStr('name', 'Alice');
    $a->setInt('age', 25);
    $a->setStr('email', 'a@mail.com');
    $users->insert($a);
    $b = new Doc();
    $b->setStr('name', 'Bob');
    $b->setInt('age', 30);
    $b->setStr('email', 'b@mail.com');
    $users->insert($b);
    return $db;
}

function idx_tmp(string $name): string
{
    $dir = dirname(__DIR__) . '/build/tmp';
    if (!is_dir($dir)) {
        mkdir($dir, 0777, true);
    }
    return $dir . '/' . $name;
}

function idx_del(string ...$paths): void
{
    foreach ($paths as $p) {
        if (is_file($p)) {
            @unlink($p);
        }
    }
}

function test_create_index(): void
{
    $db = idx_seed();
    $users = $db->collection('users');
    $users->createIndex('by_email', ['email']);
    check(count($users->indexes()) === 1, 'one index');
}

function test_index_find(): void
{
    $db = idx_seed();
    $users = $db->collection('users');
    $users->createIndex('by_email', ['email']);

    $cond = new Doc();
    $cond->setStr('email', 'a@mail.com');
    $r = $users->find($cond);
    check(count($r) === 1, 'one hit');
    if (count($r) === 1) {
        eq($r[0]->getStr('name'), 'Alice', 'right doc');
    }
}

function test_unique_index(): void
{
    $db = idx_seed();
    $users = $db->collection('users');
    $users->createUniqueIndex('by_email', ['email']);

    $dup = new Doc();
    $dup->setStr('name', 'Charlie');
    $dup->setStr('email', 'a@mail.com');
    eq(throws(fn () => $users->insert($dup)), UniqueError::class,
       'duplicate insert throws');
    eq($users->docCount(), 2, 'nothing stored');
}

function test_drop_index(): void
{
    $db = idx_seed();
    $users = $db->collection('users');
    $users->createIndex('by_email', ['email']);
    check(count($users->indexes()) === 1, 'created');
    check($users->dropIndex('by_email'), 'dropped');
    check(count($users->indexes()) === 0, 'gone');
}

function test_composite_index(): void
{
    $db = idx_seed();
    $users = $db->collection('users');
    $users->createIndex('by_name_age', ['name', 'age']);
    check(count($users->indexes()) === 1, 'composite created');
}

function test_index_same_results(): void
{
    $db = idx_seed();
    $users = $db->collection('users');

    $cond = new Doc();
    $cond->setStr('email', 'a@mail.com');
    $r1 = $users->find($cond);              /* without index */

    $users->createIndex('by_email', ['email']);
    $r2 = $users->find($cond);              /* with index */

    check(count($r1) === count($r2), 'same size');
    if (count($r1) === 1 && count($r2) === 1) {
        eq($r1[0]->getStr('name'), $r2[0]->getStr('name'), 'same doc');
    }
}

/* UniqueError IS-A ConstraintError (python: UniqueError <
 * ConstraintError; C: both map to UTINYDB_ERR_CONSTRAINT). */
function test_unique_is_constraint_error(): void
{
    check(is_subclass_of(UniqueError::class, ConstraintError::class),
          'UniqueError extends ConstraintError');

    $db = Database::memory();
    $users = $db->collection('users');
    $a = new Doc();
    $a->setStr('email', 'x@y.z');
    $users->insert($a);
    $b = new Doc();
    $b->setStr('email', 'x@y.z');
    $users->insert($b);

    eq(throws(fn () => $users->createUniqueIndex('ux', ['email'])),
       UniqueError::class, 'creating over violations throws');
}

function test_unique_index_on_existing_data(): void
{
    $db = Database::memory();
    $users = $db->collection('users');
    $a = new Doc();
    $a->setStr('email', 'a@b.c');
    $users->insert($a);
    $b = new Doc();
    $b->setStr('email', 'a@b.c');
    $users->insert($b);

    eq(throws(fn () => $users->createUniqueIndex('ux', ['email'])),
       UniqueError::class, 'throws on violating data');
    check(count($users->indexes()) === 0, 'NOT stored (python)');
}

function test_unique_survives_reload(): void
{
    $path = idx_tmp('idx_reload.json');
    idx_del($path);

    $db1 = Database::open($path);
    notNull($db1, 'open create');
    $users = $db1->collection('users');
    $users->createUniqueIndex('by_email', ['email']);
    $a = new Doc();
    $a->setStr('email', 'a@b.c');
    $users->insert($a);
    check($db1->save(), 'saved');
    unset($db1);

    $db2 = Database::open($path);
    notNull($db2, 'reopen');
    $u2 = $db2->collection('users');
    $infos = $u2->indexes();
    check(count($infos) === 1, 'one index reloaded');
    if (count($infos) === 1) {
        check($infos[0]->unique, 'still unique');
        check($infos[0]->fields === ['email'], 'fields reloaded');
    }
    /* unique still enforced after reload */
    $dup = new Doc();
    $dup->setStr('email', 'a@b.c');
    eq(throws(fn () => $u2->insert($dup)), UniqueError::class,
       'duplicate rejected after reload');
    idx_del($path);
}

function test_manual_unique_violation_detected_on_reload(): void
{
    $path = idx_tmp('idx_corrupt.json');
    idx_del($path);

    /* hand-written file: duplicate emails + declared unique index
     * (C/Java array shape) */
    $json = <<<'JSON'
{
  "_meta": {
    "version": 1,
    "indexes": {
      "users": [
        {"fields": ["email"], "unique": true}
      ]
    }
  },
  "users": [
    {"email": "a@b.c", "_id": 1},
    {"email": "a@b.c", "_id": 2}
  ]
}
JSON;
    file_put_contents($path, $json . "\n");

    /* open must NOT expose the corrupt data: UniqueError at load ->
     * documented policy (same as C++/Java) = empty database */
    $db = Database::open($path);
    notNull($db, 'open does not crash');
    check($db->collectionCount() === 0, 'empty database (documented)');
    idx_del($path);
}

function test_index_on_nested_field(): void
{
    $db = Database::memory();
    $users = $db->collection('users');

    $a = new Doc();
    $a->setStr('name', 'Alice');
    $a->setValue('counters', ['views' => 10]);
    $users->insert($a);

    $b = new Doc();
    $b->setStr('name', 'Bob');
    $b->setValue('counters', ['views' => 10]);
    $users->insert($b);

    $users->createIndex('by_views', ['counters.views']);

    $cond = new Doc();
    $cond->setValue('counters', ['views' => 10]);
    $r = $users->find($cond);
    check(count($r) === 2, 'both docs');
}

function test_export_includes_meta(): void
{
    $path = idx_tmp('idx_export.json');
    idx_del($path);

    $db = Database::open($path);
    $users = $db->collection('users');
    $users->createIndex('by_name', ['name']);
    $a = new Doc();
    $a->setStr('name', 'Alice');
    $users->insert($a);
    check($db->save(), 'saved');
    unset($db);

    $json = @file_get_contents($path);
    check($json !== false && $json !== '', 'file readable');
    if ($json !== false && $json !== '') {
        check(str_contains($json, '"_meta"'), '_meta present');
        check(str_contains($json, '"indexes"'), 'indexes present');
        check(str_contains($json, '"users"'), 'users present');
        check(str_contains($json, '"name"'), 'field present');
        check(str_contains($json, '"unique": false'), 'flag written');
    }
    idx_del($path);
}

function test_import_merge_keeps_local(): void
{
    $src = idx_tmp('idx_src.json');
    idx_del($src);

    /* source file: users with a doc, NO indexes */
    $sdb = Database::open($src);
    $susers = $sdb->collection('users');
    $a = new Doc();
    $a->setStr('name', 'Alice');
    $susers->insert($a);
    check($sdb->save(), 'source saved');
    unset($sdb);

    /* target keeps its own local index across the import */
    $db = Database::memory();
    $users = $db->collection('users');
    $users->createIndex('by_name', ['name']);
    check($db->importFrom($src, 'merge'), 'import ok');

    $infos = $users->indexes();
    check(count($infos) === 1, 'index kept');
    if (count($infos) === 1) {
        check(!$infos[0]->unique, 'non-unique kept');
        check($infos[0]->fields === ['name'], 'fields kept');
    }
    check($users->docCount() === 1, 'row imported');
    idx_del($src);
}
