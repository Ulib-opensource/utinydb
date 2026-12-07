<?php
declare(strict_types=1);

/**
 * Bench — UTinyDB micro-benchmark (same measurements as the C / C++ /
 * Java benches): insert 1k / 10k, insert_many, find on a field, save,
 * reload.
 *
 * Run: `make bench` from php/.
 */

require dirname(__DIR__) . '/src/autoload.php';

use UtinyDB\Database;
use UtinyDB\Doc;
use UtinyDB\OpenOptions;

function now_us(): int
{
    return (int) (microtime(true) * 1_000_000);
}

function row(string $label, int $totalUs, int $n, string $unit): void
{
    $per = $n > 0 ? $totalUs / $n : 0.0;
    $rate = $per > 0 ? 1_000_000 / $per : 0;
    printf("  %-30s %10d us   %12.0f %s/s\n", $label, $totalUs, $rate, $unit);
}

const N = 10000;

echo 'UTinyDB (PHP) micro-benchmark — ' . N . " docs\n";
echo "==================================================\n";

$db = Database::memory();
$bench = $db->collection('bench');

// single insert 1k (auto-save off: memory db)
{
    $small = $db->collection('small');
    $t0 = now_us();
    for ($i = 0; $i < 1000; $i++) {
        $d = new Doc();
        $d->setInt('i', $i);
        $small->insert($d);
    }
    row('insert 1k (auto-save off)', now_us() - $t0, 1000, 'docs');
}

// single insert 10k
{
    $t0 = now_us();
    for ($i = 0; $i < N; $i++) {
        $d = new Doc();
        $d->setInt('i', $i);
        $d->setStr('name', 'user' . $i);
        $bench->insert($d);
    }
    row('insert x N (auto-save off)', now_us() - $t0, N, 'docs');
}

// insert_many (one save)
{
    $batch = $db->collection('batch');
    $docs = [];
    for ($i = 0; $i < N; $i++) {
        $d = new Doc();
        $d->setInt('i', $i);
        $docs[] = $d;
    }
    $t0 = now_us();
    $batch->insertMany($docs);
    row('insert_many N', now_us() - $t0, N, 'docs');
}

// find x10 (match on field)
{
    $q = new Doc();
    $q->setInt('i', 1234);
    $t0 = now_us();
    $found = 0;
    for ($r = 0; $r < 10; $r++) {
        $found += count($bench->find($q));
    }
    row('find x10 (match on i)', now_us() - $t0, 10, 'queries');
    echo "  (found {$found})\n";
}

// save to a real file
$path = sys_get_temp_dir() . '/utinydb_php_bench.json';
if (is_file($path)) {
    unlink($path);
}
{
    $opts = (new OpenOptions())->autoSave(false);
    $fdb = Database::open($path, $opts);
    $col = $fdb->collection('bench');
    $docs = [];
    for ($i = 0; $i < N; $i++) {
        $d = new Doc();
        $d->setInt('i', $i);
        $d->setStr('name', 'user' . $i);
        $docs[] = $d;
    }
    $col->insertMany($docs);   // auto-save off: no write yet
    $t0 = now_us();
    $ok = $fdb->save();
    row('save N (atomic)', now_us() - $t0, N, 'docs');
    if (!$ok) {
        echo "  (save FAILED)\n";
    }
    $fdb->close();
}

// reload
{
    $t0 = now_us();
    $fdb = Database::open($path);
    $count = $fdb !== null ? $fdb->collection('bench')->count() : -1;
    row('reload N', now_us() - $t0, N, 'docs');
    echo "  (reloaded {$count} docs)\n";
    if ($fdb !== null) {
        $fdb->close();
    }
}

if (is_file($path)) {
    unlink($path);
}
echo "==================================================\n";
echo "done\n";
