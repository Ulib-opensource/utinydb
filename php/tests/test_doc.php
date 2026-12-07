<?php
declare(strict_types=1);

use UtinyDB\Doc;
use UtinyDB\ValType;

/** Doc tests: types, defaults, strict getters, copy, field removal. */

function test_doc_types(): void
{
    $d = new Doc();
    $d->setStr('s', 'hello');
    $d->setInt('i', 42);
    $d->setDbl('x', 3.5);
    $d->setBool('b', true);
    $d->setNull('n');

    check($d->getStr('s') === 'hello', 'getStr');
    eq($d->getInt('i'), 42, 'getInt');
    eqD($d->getDbl('x'), 3.5, 'getDbl');
    check($d->getBool('b'), 'getBool');
    eq($d->getType('s'), ValType::String, 'type string');
    eq($d->getType('i'), ValType::Int, 'type int');
    eq($d->getType('x'), ValType::Double, 'type double');
    eq($d->getType('b'), ValType::Bool, 'type bool');
    eq($d->getType('n'), ValType::Null, 'type null (present)');
    eq($d->getType('missing'), ValType::Null, 'type missing');
    eq($d->fieldCount(), 5, 'field count');
}

function test_doc_has(): void
{
    $d = new Doc();
    $d->setStr('a', 'x');
    $d->setNull('z');
    check($d->has('a'), 'has set field');
    check($d->has('z'), 'has null-valued field');
    check(!$d->has('b'), 'has missing field');
}

function test_doc_copy(): void
{
    $d = new Doc();
    $d->setStr('name', 'Alice');
    $d->setInt('age', 30);
    $c = $d->copy();
    check($c->getStr('name') === 'Alice', 'copy keeps fields');
    eq($c->getInt('age'), 30, 'copy keeps ints');
    $c->setStr('name', 'Bob');
    check($d->getStr('name') === 'Alice', 'copy is independent');
}

function test_doc_remove_field(): void
{
    $d = new Doc();
    $d->setStr('a', '1');
    $d->setStr('b', '2');
    $d->removeField('a');
    check(!$d->has('a'), 'field removed');
    check($d->has('b'), 'other field kept');

    // _id on a fresh doc (no real id yet) behaves like a normal field
    $d->setInt('_id', 7);
    $d->removeField('_id');
    check(!$d->has('_id'), 'fresh doc can drop _id field');
}

function test_doc_overwrite(): void
{
    $d = new Doc();
    $d->setStr('k', 'v1');
    $d->setStr('k', 'v2');
    check($d->getStr('k') === 'v2', 'overwrite keeps one entry');
    eq($d->fieldCount(), 1, 'no duplicate keys');
    $d->setInt('k', 5);
    eq($d->getInt('k'), 5, 'type change on overwrite');
}

function test_doc_defaults(): void
{
    $d = new Doc();
    isNull($d->getStr('missing'), 'getStr default null');
    eq($d->getInt('missing'), 0, 'getInt default 0');
    eqD($d->getDbl('missing'), 0.0, 'getDbl default 0');
    check(!$d->getBool('missing'), 'getBool default false');
    eq($d->getId(), -1, 'default id -1');
    eq($d->fieldCount(), 0, 'default empty');
    // coercion, like the C/C++ builds
    $d->setDbl('pi', 3.14);
    eq($d->getInt('pi'), 3, 'getInt coerces float (truncates)');
    $d->setInt('n', 7);
    eqD($d->getDbl('n'), 7.0, 'getDbl coerces int');
    $d->setBool('t', true);
    eq($d->getInt('t'), 1, 'getInt coerces bool');
    // strict getters do NOT coerce
    check($d->tryGetInt('pi') === null, 'tryGetInt strict on float');
    check($d->tryGetDbl('n') === null, 'tryGetDbl strict on int');
}

function test_doc_try_get(): void
{
    $d = new Doc();
    $d->setStr('s', 'hello');
    $d->setInt('i', 42);
    $d->setDbl('x', 3.5);
    $d->setBool('b', true);
    $d->setNull('n');

    eq($d->tryGetStr('s'), 'hello', 'tryGetStr hit');
    check($d->tryGetStr('i') === null, 'tryGetStr wrong type');
    check($d->tryGetStr('missing') === null, 'tryGetStr missing');
    eq($d->tryGetInt('i'), 42, 'tryGetInt hit');
    check($d->tryGetInt('s') === null, 'tryGetInt wrong type');
    check($d->tryGetInt('missing') === null, 'tryGetInt missing');
    eqD($d->tryGetDbl('x'), 3.5, 'tryGetDbl hit');
    check($d->tryGetDbl('i') === null, 'tryGetDbl wrong type');
    eq($d->tryGetBool('b'), true, 'tryGetBool hit');
    check($d->tryGetBool('i') === null, 'tryGetBool wrong type');
    // a null VALUE is present but not a string
    check($d->tryGetStr('n') === null, 'tryGetStr on null value');
    check($d->has('n'), 'but the field exists');
}

function test_doc_fields_copy(): void
{
    $d = new Doc();
    $d->setStr('a', '1');
    $d->setInt('b', 2);
    $f = $d->fields();
    eq(count($f), 2, 'fields size');
    // insertion order preserved
    $keys = array_keys($f);
    eq($keys[0], 'a', 'first key order');
    eq($keys[1], 'b', 'second key order');
    // PHP arrays are values: the returned copy is independent
    $f['c'] = 3;
    eq($d->fieldCount(), 2, 'returned array is a copy');
}
