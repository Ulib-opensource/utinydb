<?php
declare(strict_types=1);

use UtinyDB\Database;
use UtinyDB\Doc;
use UtinyDB\OpenOptions;

/** Persistence: save/reload, atomicity, batch, backup, read-only, compact. */

function ut_tmp(string $name): string
{
    return dirname(__DIR__) . '/build/tmp/' . $name;
}

function ut_read(string $path): string
{
    $c = @file_get_contents($path);
    return $c === false ? '' : $c;
}

function ut_delete(string ...$paths): void
{
    foreach ($paths as $p) {
        if (is_file($p)) {
            @unlink($p);
        }
    }
}

function test_save_and_reload(): void
{
    $path = ut_tmp('save_reload.json');
    ut_delete($path);
    {
        $db = Database::open($path);
        notNull($db, 'open ok');
        $d = new Doc();
        $d->setStr('name', 'Alice');
        $db->collection('users')->insert($d);
        check($db->save(), 'save ok');
        check(!$db->isDirty(), 'clean after save');
        $db->close();
    }
    {
        $db = Database::open($path);
        notNull($db, 'reopen ok');
        eq($db->collection('users')->count(), 1, 'persisted count');
        eq($db->collection('users')->get(1)->getStr('name'), 'Alice', 'persisted data');
        $db->close();
    }
    ut_delete($path);
}

function test_auto_save(): void
{
    $path = ut_tmp('autosave.json');
    ut_delete($path);
    {
        $db = Database::open($path);
        $d = new Doc();
        $d->setStr('v', 'immediate');
        $db->collection('c')->insert($d);
        check(!$db->isDirty(), 'auto-save flushed immediately');
        check(is_file($path), 'file written without explicit save');
        $db->close();
    }
    check(str_contains(ut_read($path), 'immediate'), 'content on disk');
    {
        $db = Database::open($path);
        eq($db->collection('c')->count(), 1, 'roundtrip');
        $db->close();
    }
    ut_delete($path);
}

function test_export(): void
{
    $src = ut_tmp('export_src.json');
    $dst = ut_tmp('export_dst.json');
    ut_delete($src, $dst);
    $db = Database::open($src);
    $d = new Doc();
    $d->setStr('v', 'x');
    $db->collection('c')->insert($d);
    check($db->exportTo($dst), 'exportTo ok');
    check(is_file($dst), 'export file exists');
    $db2 = Database::open($dst);
    eq($db2->collection('c')->count(), 1, 'export readable');
    $db2->close();
    $db->close();
    ut_delete($src, $dst);
}

function test_reload(): void
{
    $path = ut_tmp('reload.json');
    ut_delete($path);
    $db = Database::open($path);
    $d = new Doc();
    $d->setStr('v', 'one');
    $db->collection('c')->insert($d);
    check($db->save(), 'seed save');

    // simulate an external writer
    $external = '{"_meta":{"version":1},"c":[{"_id":1,"v":"two"},'
        . '{"_id":2,"v":"three"}]}';
    file_put_contents($path, $external);

    check($db->reload(), 'reload ok');
    eq($db->collection('c')->count(), 2, 'sees external change');
    eq($db->collection('c')->get(2)->getStr('v'), 'three', 'external doc');
    $db->close();
    ut_delete($path);
}

function test_in_memory(): void
{
    $db = Database::memory();
    notNull($db, 'memory ok');
    $d = new Doc();
    $d->setStr('v', 'x');
    $db->collection('c')->insert($d);
    check($db->save(), 'memory save -> true');
    check($db->reload(), 'memory reload -> true');
    check($db->compact(), 'memory compact -> true');
    // export always writes to the given target, even from a memory db
    $exp = ut_tmp('memory_export.json');
    ut_delete($exp);
    check($db->exportTo($exp), 'memory export -> true');
    check(is_file($exp), 'export writes the target file');
    ut_delete($exp);
    eq($db->collection('c')->count(), 1, 'data kept');
    $db->close();
}

function test_json_special_chars(): void
{
    $path = ut_tmp('special.json');
    ut_delete($path);
    $db = Database::open($path);
    $d = new Doc();
    $d->setStr('q', "quote \" backslash \\ newline \n tab \t");
    $d->setStr('u', "café ✓ 🌍");
    $db->collection('c')->insert($d);
    check($db->save(), 'save');
    $db->close();

    $db2 = Database::open($path);
    $back = $db2->collection('c')->get(1);
    eq($back->getStr('q'), "quote \" backslash \\ newline \n tab \t", 'escaped roundtrip');
    eq($back->getStr('u'), "café ✓ 🌍", 'unicode roundtrip');
    $db2->close();
    ut_delete($path);
}

function test_null_values(): void
{
    $path = ut_tmp('nulls.json');
    ut_delete($path);
    $db = Database::open($path);
    $d = new Doc();
    $d->setStr('s', 'x');
    $d->setNull('n');
    $db->collection('c')->insert($d);
    check($db->save(), 'save');
    $db->close();

    $db2 = Database::open($path);
    $back = $db2->collection('c')->get(1);
    check($back->has('n'), 'null field present after reload');
    eq($back->getType('n'), UtinyDB\ValType::Null, 'still null type');
    isNull($back->getStr('n'), 'null value reads as null');
    $db2->close();
    ut_delete($path);
}

function test_save_reload_status(): void
{
    $path = ut_tmp('status.json');
    ut_delete($path);
    {
        $db = Database::open($path);
        notNull($db, 'open ok');
        $d = new Doc();
        $d->setStr('name', 'x');
        $db->collection('c')->insert($d);
        check($db->save(), 'save ok -> true');
        check($db->reload(), 'reload valid file -> true');
        $db->close();
    }
    // invalid content: reload -> false + predictable empty state
    file_put_contents($path, '{ this is not json');
    {
        $db = Database::open($path);
        notNull($db, 'open on invalid file still works');
        eq($db->collectionCount(), 0, 'invalid content -> empty db');
        check(!$db->reload(), 'reload invalid -> false');
        eq($db->collectionCount(), 0, 'still empty after failed reload');
        check($db->save(), 'save after failure works');
        $db->close();
    }
    ut_delete($path);
}

function test_open_unusable_path(): void
{
    // a directory is not a database file
    $dir = ut_tmp('not_a_file');
    if (!is_dir($dir)) {
        mkdir($dir, 0777, true);
    }
    isNull(Database::open($dir), 'directory -> null');
    rmdir($dir);

    // missing parent directory -> null
    isNull(Database::open('no_such_dir/data.json'), 'missing parent -> null');

    // oversize file guard via OpenOptions
    $big = ut_tmp('big.json');
    file_put_contents($big, str_repeat('x', 1000));
    $ro = (new OpenOptions())->maxFileBytes(100);
    isNull(Database::open($big, $ro), 'oversize -> null');
    ut_delete($big);
}

function test_read_only(): void
{
    $path = ut_tmp('ro.json');
    ut_delete($path);
    {
        $db = Database::open($path);
        $d = new Doc();
        $d->setStr('name', 'x');
        $db->collection('c')->insert($d);
        check($db->save(), 'seed save');
        $db->close();
    }
    $opts = (new OpenOptions())->readOnly(true);
    $db = Database::open($path, $opts);
    notNull($db, 'read-only open ok');
    check($db->isReadOnly(), 'flag set');
    check($db->reload(), 'read-only reload ok');
    check(!$db->save(), 'read-only save -> false');
    check(!$db->lastSaveOk(), 'lastSaveOk false');
    check(!$db->compact(), 'read-only compact -> false');
    // in-memory edits still work, they just never hit the disk
    $d2 = new Doc();
    $d2->setStr('name', 'y');
    $db->collection('c')->insert($d2);
    check($db->isDirty(), 'edit marks dirty');
    $db->close();   // skips save in read-only mode
    $content = ut_read($path);
    check(!str_contains($content, '"y"'), 'read-only db never wrote the disk');
    ut_delete($path);
}

function test_backup(): void
{
    $path = ut_tmp('bak.json');
    $bak = ut_tmp('bak.json.bak');
    ut_delete($path, $bak);

    $opts = (new OpenOptions())->backup(true);
    {
        $db = Database::open($path, $opts);
        $d = new Doc();
        $d->setStr('v', 'first');
        $db->collection('c')->insert($d);   // auto-save creates the file
        check(is_file($path), 'file written');
        check(!is_file($bak), 'no bak before the first overwrite');
        $d2 = new Doc();
        $d2->setStr('v', 'second');
        $db->collection('c')->insert($d2);  // auto-save overwrites -> bak
        check(is_file($bak), '.bak exists after overwrite');
        $db->close();
    }
    // .bak holds the PREVIOUS content (one save behind)
    $bakContent = ut_read($bak);
    check(str_contains($bakContent, 'first'), 'bak has old content');
    check(!str_contains($bakContent, 'second'), 'bak is not current');
    ut_delete($path, $bak);
}

function test_batch_single_save(): void
{
    $path = ut_tmp('batch.json');
    ut_delete($path);
    {
        $db = Database::open($path);
        $d = new Doc();
        $d->setStr('v', 'seed');
        $db->collection('c')->insert($d);
        check($db->save(), 'seed saved');

        // auto_save is ON, but a batch defers the write until endBatch
        $db->beginBatch();
        $a = new Doc();
        $a->setStr('v', 'a');
        $b = new Doc();
        $b->setStr('v', 'b');
        $db->collection('c')->insert($a);
        $db->collection('c')->insert($b);
        check(!str_contains(ut_read($path), '"a"'), 'no write while batch is open');
        check($db->endBatch(), 'endBatch flushes');
        $content = ut_read($path);
        check(str_contains($content, '"a"'), 'batch written');
        check(str_contains($content, '"b"'), 'batch written 2');
        check(!$db->isDirty(), 'clean after endBatch');

        // insertMany with auto_save: one logical save, ids returned
        $many = [new Doc(), new Doc(), new Doc(), new Doc(), new Doc()];
        $ids = $db->collection('c')->insertMany($many);
        eq(count($ids), 5, 'insertMany ids');
        check(!$db->isDirty(), 'insertMany flushed');
        $db->close();
    }
    ut_delete($path);
}

function test_auto_save_off_close_flush(): void
{
    $path = ut_tmp('asoff.json');
    ut_delete($path);
    {
        $opts = (new OpenOptions())->autoSave(false);
        $db = Database::open($path, $opts);
        notNull($db, 'open');
        $d = new Doc();
        $d->setStr('v', 'late');
        $db->collection('c')->insert($d);
        check($db->isDirty(), 'dirty while auto-save off');
        check(!is_file($path), 'nothing written yet');
        $db->close();   // flushes pending changes (like the C++ dtor)
    }
    check(is_file($path), 'close wrote the pending change');
    check(str_contains(ut_read($path), 'late'), 'close content ok');
    ut_delete($path);
}

function test_compact(): void
{
    $path = ut_tmp('compact.json');
    ut_delete($path);
    $db = Database::open($path);
    for ($i = 0; $i < 3; $i++) {
        $d = new Doc();
        $d->setStr('pad', str_repeat('x', 50));
        $db->collection('c')->insert($d);
    }
    check($db->save(), 'save (pretty)');
    check(str_contains(ut_read($path), "\n"), 'pretty has newlines');
    check($db->compact(), 'compact ok');
    check(!$db->isDirty(), 'compact clears dirty');
    check($db->lastSaveOk(), 'compact status');
    $content = ut_read($path);
    check(!str_contains($content, "\n"), 'compact = no newlines');
    check($db->reload(), 'reload after compact');
    eq($db->collection('c')->count(), 3, 'data intact');
    $db->close();
    ut_delete($path);
}

function test_save_errors(): void
{
    $db = Database::memory();
    $d = new Doc();
    $d->setStr('v', 'x');
    $db->collection('c')->insert($d);

    check(!$db->exportTo('no_such_dir/out.json'), 'export bad dir -> false');
    $okPath = ut_tmp('export_ok.json');
    ut_delete($okPath);
    check($db->exportTo($okPath), 'export ok -> true');
    ut_delete($okPath);
    $db->close();
}
