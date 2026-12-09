<?php
declare(strict_types=1);

use UtinyDB\Database;
use UtinyDB\Doc;
use UtinyDB\MigrationError;
use UtinyDB\OpenOptions;

/**
 * Migrations — port of python/tests/test_migration_format.py
 * (TestMigrations + version persistence). The file-format / _id
 * policy tests of that file live in test_format / test_persistence /
 * test_jsonl.
 */

/* one-shot: add migrated=1 to every doc of every collection */
function mig_add_flag(Database $db): void
{
    for ($i = 0; $i < $db->collectionCount(); $i++) {
        foreach ($db->collectionAt($i)->findAll() as $d) {
            $d->setInt('migrated', 1);
        }
    }
}

function mig_step2(Database $db): void
{
    for ($i = 0; $i < $db->collectionCount(); $i++) {
        foreach ($db->collectionAt($i)->findAll() as $d) {
            $d->setInt('step', 2);
        }
    }
}

function mig_step3(Database $db): void
{
    for ($i = 0; $i < $db->collectionCount(); $i++) {
        foreach ($db->collectionAt($i)->findAll() as $d) {
            $d->setInt('step', 3);
        }
    }
}

function mig_noop(Database $db): void
{
    /* keep */
}

function test_mig_version_property(): void
{
    Database::clearMigrations();
    $db = Database::memory();
    eq($db->version, 1, 'live version');
    eq(Database::FORMAT_VERSION, 1, 'FORMAT_VERSION');
}

function test_mig_one_shot(): void
{
    Database::clearMigrations();
    $db = Database::memory();
    $a = new Doc();
    $a->setStr('name', 'A');
    $db->collection('users')->insert($a);

    eq($db->migrate(2, 'mig_add_flag'), 2, 'migrate returns 2');
    eq($db->version, 2, 'version bumped');
    $got = $db->collection('users')->find(new Doc())[0];
    eq($got->getInt('migrated'), 1, 'doc migrated');
}

function test_mig_registered_chain(): void
{
    Database::clearMigrations();
    $db = Database::memory();
    $a = new Doc();
    $a->setStr('name', 'A');
    $db->collection('users')->insert($a);

    Database::registerMigration(1, 2, 'mig_step2');
    Database::registerMigration(2, 3, 'mig_step3');
    eq($db->migrate(3), 3, 'chain reaches 3');
    eq($db->version, 3, 'version 3');
    $got = $db->collection('users')->find(new Doc())[0];
    eq($got->getInt('step'), 3, 'last step applied');
    Database::clearMigrations();          // test isolation
}

function test_mig_downwards_rejected(): void
{
    Database::clearMigrations();
    $db = Database::memory();
    eq(throws(fn () => $db->migrate(0, 'mig_noop')), MigrationError::class,
       'downwards throws');
    eq($db->version, 1, 'unchanged');
}

function test_mig_missing_link(): void
{
    Database::clearMigrations();
    $db = Database::memory();
    eq(throws(fn () => $db->migrate(5)), MigrationError::class,
       'missing link throws');
    eq($db->version, 1, 'unchanged');
}

function test_mig_auto_on_open(): void
{
    Database::clearMigrations();
    $path = ut_tmp('mig_php_auto.json');
    ut_delete($path);

    $db = Database::open($path);
    notNull($db, 'open create');
    $a = new Doc();
    $a->setStr('name', 'A');
    $db->collection('users')->insert($a);
    check($db->save(), 'saved');
    $db->close();

    Database::registerMigration(1, 2, 'mig_add_flag');
    $opts = new OpenOptions();
    $opts->autoMigrate = true;
    $db2 = Database::open($path, $opts);
    notNull($db2, 'open with autoMigrate');
    if ($db2 !== null) {
        eq($db2->version, 2, 'auto-migrated to 2');
        $got = $db2->collection('users')->find(new Doc())[0];
        eq($got->getInt('migrated'), 1, 'doc migrated');
        $db2->close();
    }
    Database::clearMigrations();
    ut_delete($path);
}

function test_mig_persists_version(): void
{
    Database::clearMigrations();
    $path = ut_tmp('mig_php_persist.json');
    ut_delete($path);

    $db = Database::open($path);
    notNull($db, 'open create');
    $a = new Doc();
    $a->setStr('name', 'A');
    $db->collection('users')->insert($a);
    eq($db->migrate(2, 'mig_noop'), 2, 'migrated');
    $db->close();                          // dirty save writes version 2

    $json = @file_get_contents($path);
    check($json !== false && str_contains($json, '"version": 2'),
          'version persisted');
    ut_delete($path);
}
