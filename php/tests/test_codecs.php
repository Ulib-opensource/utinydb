<?php
declare(strict_types=1);
/* Content codecs + pluggable storage + caching middleware (python
 * tests/test_storage_backends.py: TestCodecs, TestCachingMiddleware,
 * TestPluggableStorage::custom_backend). Tests do not access private
 * members. */
require_once __DIR__ . '/lib.php';

use UtinyDB\CachingStorage;
use UtinyDB\Codec;
use UtinyDB\Database;
use UtinyDB\Doc;
use UtinyDB\FileStorage;
use UtinyDB\OpenOptions;
use UtinyDB\Storage;

function cc_clean(string $path): void
{
    foreach ([$path, $path . '.lock', $path . '.tmp'] as $f) {
        if (file_exists($f)) {
            unlink($f);
        }
    }
}

/* ---------- TestCodecs ---------- */

function test_cc_compression_roundtrip(): void
{
    $path = '/tmp/utinydb_test_cc_gz.json';
    cc_clean($path);

    $o = (new OpenOptions())->codec(Codec::Gzip);
    $db = Database::open($path, $o);
    check($db !== null, 'open');
    if ($db !== null) {
        $doc = new Doc();
        $doc->setStr('name', 'Alice');
        $db->collection('users')->insert($doc);
        $db->close();
    }
    $raw = (string)file_get_contents($path);
    check(str_starts_with($raw, 'UTDBZ1:'), 'UTDBZ1 prefix');
    $db2 = Database::open($path, $o);
    check($db2 !== null, 'reopen');
    if ($db2 !== null) {
        eq($db2->collection('users')->count(), 1, 'count 1');
        $db2->close();
    }
    cc_clean($path);
}

function test_cc_compression_reads_plain(): void
{
    $path = '/tmp/utinydb_test_cc_plain.json';
    cc_clean($path);
    {
        $db = Database::open($path);
        check($db !== null, 'open plain');
        if ($db !== null) {
            $doc = new Doc();
            $doc->setStr('name', 'Alice');
            $db->collection('users')->insert($doc);
            $db->close();
        }
    }
    /* plain file loads even when a codec is configured */
    $o = (new OpenOptions())->codec(Codec::Gzip);
    $db2 = Database::open($path, $o);
    check($db2 !== null, 'reopen with codec');
    if ($db2 !== null) {
        eq($db2->collection('users')->count(), 1, 'count 1');
        $db2->close();
    }
    cc_clean($path);
}

function test_cc_encryption_roundtrip(): void
{
    $path = '/tmp/utinydb_test_cc_enc.json';
    cc_clean($path);

    $o = (new OpenOptions())->codec(Codec::Encrypt)->passphrase('s3cret');
    $db = Database::open($path, $o);
    check($db !== null, 'open');
    if ($db !== null) {
        $doc = new Doc();
        $doc->setStr('name', 'Alice');
        $doc->setStr('ssn', '123-45-6789');
        $db->collection('users')->insert($doc);
        $db->close();
    }
    $raw = (string)file_get_contents($path);
    check(str_starts_with($raw, 'UTDBE1:'), 'UTDBE1 prefix');
    check(!str_contains($raw, '123-45-6789'), 'no plaintext');
    $db2 = Database::open($path, $o);
    check($db2 !== null, 'reopen');
    if ($db2 !== null) {
        eq($db2->collection('users')->count(), 1, 'count 1');
        $q = new Doc();
        $q->setStr('ssn', '123-45-6789');
        eq(count($db2->collection('users')->find($q)), 1, 'value back');
        $db2->close();
    }
    cc_clean($path);
}

function test_cc_encryption_requires_passphrase(): void
{
    $path = '/tmp/utinydb_test_cc_nopass.json';
    cc_clean($path);
    $o = (new OpenOptions())->codec(Codec::Encrypt);
    $db = Database::open($path, $o);
    check($db === null, 'no passphrase fails the open');
    cc_clean($path);
}

function test_cc_codec_requires_file_storage(): void
{
    $path = '/tmp/utinydb_test_cc_st.json';
    cc_clean($path);
    $file = new FileStorage($path);
    $o = (new OpenOptions())->codec(Codec::Gzip);
    $db = Database::openStorage($file, $o);
    check($db === null, 'codecs are file-only');
    $db = Database::openStorage($file, new OpenOptions());
    check($db !== null, 'plain storage open');
    if ($db !== null) {
        $db->close();
    }
    cc_clean($path);
}

/* ---------- TestPluggableStorage::custom_backend ---------- */

class CcDictBackend implements Storage
{
    public string $payload = '';

    public function load(): ?string
    {
        return $this->payload === '' ? null : $this->payload;
    }

    public function save(string $json): bool
    {
        $this->payload = $json;
        return true;
    }

    public function stamp(): int
    {
        return 0;
    }
}

function test_cc_custom_backend(): void
{
    $backend = new CcDictBackend();
    $db = Database::openStorage($backend, new OpenOptions());
    check($db !== null, 'open');
    if ($db !== null) {
        $doc = new Doc();
        $doc->setStr('name', 'Alice');
        $db->collection('users')->insert($doc);
        $db->close();   /* flush through the backend */
    }
    check(str_contains($backend->payload, '"users"'), 'users saved');
    check(str_contains($backend->payload, '"_meta"'), 'meta saved');
}

/* ---------- TestCachingMiddleware ---------- */

function test_cc_cache_write_through(): void
{
    $path = '/tmp/utinydb_test_cc_wt.json';
    cc_clean($path);
    $file = new FileStorage($path);
    $mw = new CachingStorage($file);

    $db = Database::openStorage($mw, new OpenOptions());
    check($db !== null, 'open');
    if ($db !== null) {
        $doc = new Doc();
        $doc->setStr('name', 'Alice');
        $db->collection('users')->insert($doc);
        $db->close();   /* write-through */
    }
    /* second open with the same middleware: cache is warm */
    $db2 = Database::openStorage($mw, new OpenOptions());
    check($db2 !== null, 'reopen');
    if ($db2 !== null) {
        eq($db2->collection('users')->count(), 1, 'warm count');
        $db2->close();
    }
    cc_clean($path);
}

function test_cc_cache_invalidate_reread(): void
{
    $path = '/tmp/utinydb_test_cc_inv.json';
    cc_clean($path);
    $file = new FileStorage($path);
    $mw = new CachingStorage($file);

    /* missing file -> empty (python load() == {}) */
    check($mw->load() === null, 'empty load');

    check($mw->save(
        '{"users":[{"_id":1,"name":"A"}],"_meta":{"version":1}}'
    ), 'save');
    check(str_contains((string)$mw->load(), '"A"'), 'cache hit A');

    $mw->invalidate();

    /* external rewrite */
    file_put_contents($path,
        '{"users":[{"_id":1,"name":"B"}],"_meta":{"version":1}}');
    check(str_contains((string)$mw->load(), '"B"'), 'reread B');
    cc_clean($path);
}

function test_cc_cache_unbound_raises(): void
{
    $mw = new CachingStorage(null);
    /* unbound: load reports failure (python UTinyDBError) */
    check($mw->load() === null, 'unbound load fails');
    check(!$mw->save('{}'), 'unbound save fails');
}
