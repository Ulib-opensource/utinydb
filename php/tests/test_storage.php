<?php
declare(strict_types=1);
/* Storage observability + file lock (python tests/test_storage_backends.py:
 * TestPluggableStorage memory/pretty, TestFileLock, TestExternalModification).
 * Codec/caching/custom-backend tests follow with their feature commits;
 * atomic-write + corrupt-file policy already live in test_persistence /
 * test_errors. Tests do not access private members. */
require_once __DIR__ . '/lib.php';

use UtinyDB\Database;
use UtinyDB\Doc;
use UtinyDB\OpenOptions;
use UtinyDB\StorageError;

function st_clean(string $path): void
{
    foreach ([$path, $path . '.lock', $path . '.tmp'] as $f) {
        if (file_exists($f)) {
            unlink($f);
        }
    }
}

function test_st_memory_size(): void
{
    $db = Database::memory();
    $doc = new Doc();
    $doc->setStr('name', 'Alice');
    $db->collection('users')->insert($doc);
    eq($db->size(), 0, 'no backing file');
    $db->close();
}

function test_st_json_pretty_off(): void
{
    $path = '/tmp/utinydb_test_st_min.json';
    st_clean($path);

    $db = Database::open($path, (new OpenOptions())->pretty(false));
    check($db !== null, 'open');
    if ($db !== null) {
        $doc = new Doc();
        $doc->setStr('name', 'Alice');
        $db->collection('users')->insert($doc);
        check($db->save(), 'save');
        $db->close();
    }
    $raw = (string)file_get_contents($path);
    check($raw !== '', 'file written');
    check(!str_contains($raw, "\n"), 'minified');
    st_clean($path);
}

function test_st_file_lock_exclusive(): void
{
    $path = '/tmp/utinydb_test_st_lock.json';
    st_clean($path);

    $a = Database::open($path, (new OpenOptions())->fileLock(true));
    check($a !== null, 'first opener');

    /* second exclusive opener must fail (python StorageError) */
    $threw = false;
    try {
        $b = Database::open($path, (new OpenOptions())->fileLock(true));
        if ($b !== null) {
            $b->close();
        }
    } catch (StorageError $e) {
        $threw = true;
    }
    check($threw, 'second opener throws StorageError');

    $a->close();   /* releases the lock */
    $c = Database::open($path, (new OpenOptions())->fileLock(true));
    check($c !== null, 'reopen after close');
    if ($c !== null) {
        $c->close();
    }
    st_clean($path);
}

function test_st_no_lock_by_default(): void
{
    $path = '/tmp/utinydb_test_st_nolock.json';
    st_clean($path);

    $a = Database::open($path);
    check($a !== null, 'first opener');
    $b = Database::open($path);   /* no error without file_lock */
    check($b !== null, 'second opener without lock');
    if ($a !== null) {
        $a->close();
    }
    if ($b !== null) {
        $b->close();
    }
    st_clean($path);
}

function test_st_lock_released_on_close(): void
{
    $path = '/tmp/utinydb_test_st_rel.json';
    st_clean($path);

    $a = Database::open($path, (new OpenOptions())->fileLock(true));
    check($a !== null, 'open');
    if ($a !== null) {
        $doc = new Doc();
        $doc->setStr('a', '1');
        $a->collection('t')->insert($doc);
        $a->close();   /* releases the lock */
    }
    $c = Database::open($path, (new OpenOptions())->fileLock(true));
    check($c !== null, 'reopen after close');
    if ($c !== null) {
        $c->close();
    }
    st_clean($path);
}

function test_st_external_false_after_save(): void
{
    $path = '/tmp/utinydb_test_st_ext1.json';
    st_clean($path);

    $db = Database::open($path);
    check($db !== null, 'open');
    if ($db !== null) {
        $doc = new Doc();
        $doc->setStr('name', 'Alice');
        $db->collection('users')->insert($doc);   /* auto-save stamps */
        check(!$db->changedExternally(), 'no external change');
        $db->close();
    }
    st_clean($path);
}

function test_st_external_detects_and_reload(): void
{
    $path = '/tmp/utinydb_test_st_ext2.json';
    st_clean($path);

    $db = Database::open($path);
    check($db !== null, 'open');
    if ($db !== null) {
        $doc = new Doc();
        $doc->setStr('name', 'Alice');
        $db->collection('users')->insert($doc);
        check(!$db->changedExternally(), 'no external change yet');

        /* external edit: a SECOND writer appends a row */
        $ext = Database::open($path);
        check($ext !== null, 'second writer');
        if ($ext !== null) {
            $m = new Doc();
            $m->setStr('name', 'Manual');
            $ext->collection('users')->insert($m);
            $ext->close();
        }

        check($db->changedExternally(), 'detected');
        check($db->reload(), 'reload');
        eq($db->collection('users')->count(), 2, 'two rows');
        check(!$db->changedExternally(), 'stamp refreshed');
        $db->close();
    }
    st_clean($path);
}
