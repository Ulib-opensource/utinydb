<?php
declare(strict_types=1);

/**
 * Atomic update operations (python operations.py parity).
 */

use UtinyDB\Collection;
use UtinyDB\ConstraintError;
use UtinyDB\Database;
use UtinyDB\Doc;
use UtinyDB\Op;

function test_ops_increment_decrement(): void
{
    $db = Database::memory();
    $c = $db->collection('t');
    $d = new Doc();
    $d->setStr('name', 'x');
    $c->insert($d);

    $q = new Doc();
    $c->updateOps($q, [Op::increment('age', 1),
                       Op::increment('score', 2.5)]);
    $got = $c->get(1);
    eq($got->getInt('age'), 1, 'missing increments from 0');
    check($got->getType('score') === \UtinyDB\ValType::Double,
        'float amount -> double');

    $c->updateOps($q, [Op::increment('age', 4),
                       Op::decrement('age', 2)]);
    eq($got->getInt('age'), 3, '1+4-2 = 3, still int');
}

function test_ops_set_unset(): void
{
    $db = Database::memory();
    $c = $db->collection('t');
    $d = new Doc();
    $d->setInt('n', 1);
    $c->insert($d);

    $q = new Doc();
    $c->updateOps($q, [Op::set('role', 'admin'), Op::unset('n')]);
    $got = $c->get(1);
    check($got->getStr('role') === 'admin', 'set applied');
    check(!$got->has('n'), 'unset removed');

    $obj = new Doc();
    $obj->setInt('k', 7);
    $c->updateOps($q, [Op::set('meta', $obj)]);
    check($got->getType('meta') === \UtinyDB\ValType::Object,
        'nested payload stored');
    eq($got->fields()['meta']['k'], 7, 'nested value');
}

function test_ops_push_pull_add(): void
{
    $db = Database::memory();
    $c = $db->collection('t');
    $d = new Doc();
    $d->setInt('n', 1);
    $c->insert($d);
    $q = new Doc();

    $c->updateOps($q, [Op::push('tags', 'a')]);
    $got = $c->get(1);
    check($got->getType('tags') === \UtinyDB\ValType::Array,
        'array created');

    $c->updateOps($q, [Op::push('tags', 'b')]);
    $c->updateOps($q, [Op::push('tags', 'a')]);   /* dup ok */
    eq(count($got->fields()['tags']), 3, 'push appends dup');

    $c->updateOps($q, [Op::addToSet('tags', 'b')]);
    eq(count($got->fields()['tags']), 3,
        'add_to_set skips existing');
    $c->updateOps($q, [Op::addToSet('tags', 'c')]);
    eq(count($got->fields()['tags']), 4, 'add_to_set appends new');

    $c->updateOps($q, [Op::pull('tags', 'a')]);
    $tags = $got->fields()['tags'];
    eq(count($tags), 2, 'pull removed both a');
    eq($tags[0], 'b', 'order (0)');
    eq($tags[1], 'c', 'order (1)');
}

function test_ops_min_max_toggle(): void
{
    $db = Database::memory();
    $c = $db->collection('t');
    $d = new Doc();
    $d->setInt('n', 10);
    $d->setBool('flag', true);
    $c->insert($d);
    $q = new Doc();

    $c->updateOps($q, [Op::min('n', 5)]);
    $got = $c->get(1);
    eq($got->getInt('n'), 5, 'min replaces greater');

    $c->updateOps($q, [Op::min('n', 7)]);
    eq($got->getInt('n'), 5, 'min keeps smaller');

    $c->updateOps($q, [Op::max('n', 8)]);
    eq($got->getInt('n'), 8, 'max replaces smaller');

    $c->updateOps($q, [Op::max('missing', 3)]);
    eq($got->getInt('missing'), 3, 'max fills missing');

    $c->updateOps($q, [Op::toggle('flag')]);
    check($got->getBool('flag') === false,
        'toggle flips true->false');
    $c->updateOps($q, [Op::toggle('flag')]);
    check($got->getBool('flag') === true, 'toggle flips back');
    $c->updateOps($q, [Op::toggle('fresh')]);
    check($got->getBool('fresh') === true,
        'missing toggles to true');
}

function test_ops_timestamp_rename_remove(): void
{
    $db = Database::memory();
    $c = $db->collection('t');
    $d = new Doc();
    $d->setInt('old', 42);
    $d->setInt('gone', 1);
    $c->insert($d);
    $q = new Doc();

    $c->updateOps($q, [Op::currentTimestamp('seen_at'),
                       Op::renameField('old', 'renamed'),
                       Op::removeField('gone')]);
    $got = $c->get(1);

    $ts = $got->getStr('seen_at');
    notNull($ts, 'timestamp set');
    check(strlen($ts) >= 19 && str_contains($ts, 'T'),
        'ISO-8601 shape');
    eq($got->getInt('renamed'), 42, 'rename moved value');
    check(!$got->has('old'), 'old name gone');
    check(!$got->has('gone'), 'removed field gone');
}

function test_ops_id_immutable(): void
{
    $db = Database::memory();
    $c = $db->collection('t');
    $d = new Doc();
    $d->setInt('n', 1);
    $c->insert($d);
    $q = new Doc();

    $threw = false;
    try {
        $c->updateOps($q, [Op::set('_id', 99)]);
    } catch (ConstraintError $e) {
        $threw = true;
    }
    check($threw, 'set _id rejected');
    eq($c->get(1)->getInt('n'), 1, 'doc untouched');

    $threw = false;
    try {
        $c->updateOps($q, [Op::increment('_id', 1)]);
    } catch (ConstraintError $e) {
        $threw = true;
    }
    check($threw, 'inc _id rejected');

    $threw = false;
    try {
        $c->updateOps($q, [Op::renameField('_id', 'id2')]);
    } catch (ConstraintError $e) {
        $threw = true;
    }
    check($threw, 'rename _id rejected');
    eq($c->get(1)->getId(), 1, 'id still 1');

    /* whole payload rejected before ANY op runs */
    $threw = false;
    try {
        $c->updateOps($q, [Op::set('role', 'admin'),
                           Op::unset('_id')]);
    } catch (ConstraintError $e) {
        $threw = true;
    }
    check($threw, 'mixed payload rejected');
    check(!$c->get(1)->has('role'), 'first op not applied');
}

function test_ops_update_by_id(): void
{
    $db = Database::memory();
    $c = $db->collection('t');
    $d = new Doc();
    $d->setInt('n', 1);
    $c->insert($d);

    check($c->updateByIdOps(1, [Op::increment('n', 10)]),
        'by id ok');
    eq($c->get(1)->getInt('n'), 11, 'applied');
    check(!$c->updateByIdOps(42, [Op::increment('n', 10)]),
        'missing id');
}
