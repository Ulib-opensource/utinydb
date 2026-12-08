<?php
declare(strict_types=1);

/**
 * Nested values (objects & arrays) — storage, JSON round-trip,
 * dot-path queries, copy semantics, CSV cell rendering.
 */

use UtinyDB\Database;
use UtinyDB\Doc;
use UtinyDB\Json;
use UtinyDB\ValType;

function test_nested_parse(): void
{
    $db = Database::memory();
    $json = '{"name":"Ada","address":{"city":"Nice","zip":6000},' .
            '"tags":["a","b"]}';
    check(Json::parse($db, '{"c":[' . $json . ']}'), 'parse nested');
    $doc = $db->collection('c')->docAt(0);
    eq($doc->getType('address'), ValType::Object, 'object type');
    eq($doc->getType('tags'), ValType::Array, 'array type');
    $addr = $doc->fields()['address'];
    check(is_array($addr) && $addr['city'] === 'Nice', 'nested read');
    check($addr['zip'] === 6000, 'nested int preserved');
    eq($doc->fields()['tags'], ['a', 'b'], 'list preserved');
}

function test_nested_roundtrip(): void
{
    $db = Database::memory();
    $json = '{"c":[{"_id":1,"deep":{"a":{"b":[1,2,{"c":true}]}},"xs":[[1],2]}]}';
    check(Json::parse($db, $json), 'parse deep');
    $doc = $db->collection('c')->docAt(0);

    $compact = Json::write($db, false);
    $db2 = Database::memory();
    check(Json::parse($db2, $compact), 'reparse compact');
    eq($db2->collection('c')->docAt(0)->fields(), $doc->fields(),
       'compact round-trip');

    $pretty = Json::write($db, true);
    $db3 = Database::memory();
    check(Json::parse($db3, $pretty), 'reparse pretty');
    eq($db3->collection('c')->docAt(0)->fields(), $doc->fields(),
       'pretty round-trip');
}

function test_nested_query(): void
{
    $db = Database::memory();
    $c = $db->collection('t');
    $d = new Doc();
    $d->setStr('name', 'Ada');
    $d->setValue('address', ['city' => 'Nice', 'zip' => 6000]);
    $d->setValue('tags', ['x', 'y']);
    $c->insert($d);

    $q = new Doc();
    $q->setValue('address.city', 'Nice');
    eq(count($c->find($q)), 1, 'dot-path matches');

    $q2 = new Doc();
    $q2->setValue('address.city', 'Paris');
    eq(count($c->find($q2)), 0, 'dot-path mismatch');

    $q3 = new Doc();
    $q3->setValue('address.zip', 6000);
    eq(count($c->find($q3)), 1, 'nested int match');

    /* python _resolve: list indices are NOT reachable from queries */
    $q4 = new Doc();
    $q4->setValue('tags.0', 'x');
    eq(count($c->find($q4)), 0, 'list index not resolved in query');

    $q5 = new Doc();
    $q5->setValue('tags', ['x', 'y']);
    eq(count($c->find($q5)), 1, 'whole-list equality');
}

function test_nested_copy(): void
{
    $db = Database::memory();
    $c = $db->collection('t');
    $d = new Doc();
    $d->setValue('obj', ['n' => 1]);
    $c->insert($d);

    $list = $c->toList();
    $list[0]->setValue('obj', ['n' => 99]);
    $orig = $c->docAt(0);
    eq($orig->fields()['obj']['n'], 1, 'copy is independent');

    $doc = new Doc();
    $doc->setValue('obj', ['n' => 5]);
    $copy = $doc->copy();
    $copy->setValue('obj', ['n' => 7]);
    eq($doc->fields()['obj']['n'], 5, 'Doc::copy deep (COW)');
}

function test_nested_csv(): void
{
    $db = Database::memory();
    $c = $db->collection('t');
    $d = new Doc();
    $d->setStr('name', 'Ada');
    $d->setValue('address', ['city' => 'Nice']);
    $c->insert($d);

    $text = $c->toCsv();
    check(str_contains($text, '"{""city"":""Nice""}"'),
          'CSV cell is JSON (RFC-quoted)');
    /* quoted field with special chars stays one field */
    $d2 = new Doc();
    $d2->setStr('name', 'Bob');
    $d2->setValue('obj', ['s' => 'a,b']);
    $c->insert($d2);
    $text2 = $c->toCsv();
    check(str_contains($text2, '"{""s"":""a,b""}"'), 'nested CSV quoted');
}
