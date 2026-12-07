<?php
declare(strict_types=1);

/**
 * Demo — quick tour of the UTinyDB PHP API.
 *
 * Run: `make demo` from php/.
 */

require dirname(__DIR__) . '/src/autoload.php';

use UtinyDB\Database;
use UtinyDB\Doc;
use UtinyDB\FindOptions;

echo "UTinyDB (PHP) demo\n";
echo "===================\n";

// fresh file
$demoFile = __DIR__ . '/demo.json';
if (is_file($demoFile)) {
    unlink($demoFile);
}

$db = Database::open($demoFile);
$users = $db->collection('users');

$alice = new Doc();
$alice->setStr('name', 'Alice');
$alice->setInt('age', 30);
$alice->setBool('active', true);
$users->insert($alice);

$bob = new Doc();
$bob->setStr('name', 'Bob');
$bob->setInt('age', 25);
$users->insert($bob);

$charlie = new Doc();
$charlie->setStr('name', 'Charlie');
$charlie->setInt('age', 35);
$users->insert($charlie);

echo "\nInserted {$users->count()} users\n";

// simple query
$q = new Doc();
$q->setStr('name', 'Alice');
$found = $users->findOne($q);
echo "Found: {$found->getStr('name')} age={$found->getInt('age')}\n";

// comparisons
echo 'Over 25: ' . count($users->findGt('age', 25.0)) . "\n";

// sort + limit
$opts = (new FindOptions())->sortBy('age')->sortDesc(true)->limit(2);
echo 'Two oldest:';
foreach ($users->find(new Doc(), $opts) as $d) {
    echo " {$d->getStr('name')} ({$d->getInt('age')})";
}
echo "\n";

// update by id
$patch = new Doc();
$patch->setInt('age', 31);
$users->updateById(1, $patch);
echo "Alice is now {$users->get(1)->getInt('age')}\n";

// aggregations
printf("Avg age: %.4f\n", $users->avg('age'));
echo "Sum age: {$users->sumInt('age')}\n";

// batch: many writes, one save
$db->beginBatch();
for ($i = 0; $i < 100; $i++) {
    $d = new Doc();
    $d->setStr('name', 'bulk' . $i);
    $users->insert($d);
}
$db->endBatch();
echo "After bulk insert: {$users->count()} users\n";

// delete
$users->removeById(3);
echo "After deleting Charlie: {$users->count()} users\n";

echo "\nFile saved to demo.json\n";

// close + reopen to show persistence
$db->close();
$db2 = Database::open($demoFile);
echo "Reopened: {$db2->collection('users')->count()} users\n";
$db2->close();

if (is_file($demoFile)) {
    unlink($demoFile);
}
