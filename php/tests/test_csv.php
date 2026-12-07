<?php
declare(strict_types=1);

/**
 * RFC 4180 CSV import/export (utdb-csv spec v1). Shares the binary
 * fixtures in ../../c/tests/fixtures/ with the other builds.
 */

use UtinyDB\Collection;
use UtinyDB\CsvOptions;
use UtinyDB\Database;
use UtinyDB\Doc;
use UtinyDB\ValType;

function csv_fx(string $name): string
{
    return dirname(__DIR__, 2) . '/c/tests/fixtures/' . $name;
}

/* ------------------------------------------------------------ */
/* Export                                                        */
/* ------------------------------------------------------------ */

function test_csv_export_crlf_minimal(): void
{
    $db = Database::memory();
    $c = $db->collection('t');
    $d = new Doc();
    $d->setStr('plain', 'abc');
    $d->setStr('comma', 'x,y');
    $d->setStr('quote', 'he said "hi"');
    $d->setStr('space', ' spaced ');
    $c->insert($d);

    $text = $c->toCsv();
    check(str_contains($text, "\r\n"), 'CRLF endings');
    check(str_starts_with($text, '_id,'), '_id first column');
    check(str_contains($text, '"x,y"'), 'comma field quoted');
    check(str_contains($text, '"he said ""hi"""'),
          'internal quotes doubled');
    check(str_contains($text, ", spaced \r\n"),
          'spaces are data (never trimmed)');
    check(strpos($text, "\n") === strpos($text, "\r\n") + 1,
          'no bare LF outside CRLF');
}

function test_csv_export_bom_header_escape(): void
{
    $db = Database::memory();
    $c = $db->collection('t');
    $d = new Doc();
    $d->setStr('cmd', '=1+2');
    $d->setInt('n', 3);
    $c->insert($d);

    $o = new CsvOptions();
    $o->bom = true;
    $o->escapeFormulas = true;
    $text = $c->toCsv($o);
    check(str_starts_with($text, "\\xEF\\xBB\\xBF") ||
          str_starts_with($text, "\xEF\xBB\xBF"), 'BOM = EF BB BF');
    check(str_contains($text, "'=1+2"), 'formula escaped');
    check(str_contains($text, ",3\r\n"), 'numbers untouched');

    $o->bom = false;
    $o->header = false;
    $text = $c->toCsv($o);
    check(!str_contains($text, '_id'),
          'header=0 writes no header row');
    check(str_contains($text, "'=1+2"), 'still escaped');
}

/* ------------------------------------------------------------ */
/* Import                                                        */
/* ------------------------------------------------------------ */

function test_csv_import_inference(): void
{
    $db = Database::memory();
    $c = $db->collection('t');
    eq($c->fromCsv("i,s,b,f,empty\n-3,007,true,2.5,\r\n"), 1,
       'one row imported');
    $doc = $c->get(1);
    notNull($doc, 'doc exists');
    if ($doc === null) {
        return;
    }
    eq($doc->tryGetInt('i'), -3, 'int inference');
    eq($doc->getType('s'), ValType::String,
       'leading zero stays a string');
    eq($doc->getStr('s'), '007', 'leading zero value');
    eq($doc->tryGetBool('b'), true, 'true -> bool');
    eqD($doc->tryGetDbl('f') ?? 0.0, 2.5, 'float inference');
    eq($doc->getType('empty'), ValType::Null, 'empty -> null');
}

function test_csv_import_quoted_always_string(): void
{
    $db = Database::memory();
    $c = $db->collection('t');
    eq($c->fromCsv("a,b,c\n\"007\",\"\",\"30\"\r\n"), 1, 'one row');
    $doc = $c->get(1);
    notNull($doc, 'doc exists');
    if ($doc === null) {
        return;
    }
    eq($doc->getType('a'), ValType::String, '"007" is a string');
    eq($doc->getStr('a'), '007', '"007" value');
    eq($doc->getType('b'), ValType::String, '"" is an empty string');
    eq($doc->getStr('b'), '', '"" value');
    eq($doc->getType('c'), ValType::String, '"30" is a string');
    eq($doc->getStr('c'), '30', '"30" value');
}

function test_csv_import_ragged_atomic(): void
{
    $db = Database::memory();
    $c = $db->collection('t');
    eq($c->fromCsv("a,b,c\n1\r\n"), 1, 'short row ok');
    $doc = $c->get(1);
    notNull($doc, 'doc exists');
    if ($doc === null) {
        return;
    }
    eq($doc->tryGetInt('a'), 1, 'first cell kept');
    eq($doc->getType('b'), ValType::Null, 'missing cell = null');
    eq($doc->getType('c'), ValType::Null, 'missing cell = null 2');

    eq($c->fromCsv("a,b\n1,2,3\n"), -1, 'too many cells -> -1');
    eq($c->count(), 1, 'collection unchanged (atomic)');
}

function test_csv_import_errors(): void
{
    $db = Database::memory();
    $c = $db->collection('t');
    eq($c->fromCsv("a,a\n1,2\n"), -1, 'duplicate header');
    eq($c->fromCsv("a,b\n"), 0, 'header only = 0 rows');
    $o = new CsvOptions();
    $o->header = false;
    eq($c->fromCsv("1,2\n3,4\n", $o), -1, 'header=0 refused');
    eq($c->fromCsv("a,b\n\"unterminated"), -1, 'unterminated quote');
    eq($c->fromCsv(''), 0, 'empty file = 0 rows');
    eq($c->count(), 0, 'nothing was imported');
}

function test_csv_import_id_policy(): void
{
    $db = Database::memory();
    $c = $db->collection('t');
    eq($c->fromCsv("_id,x\n1,a\n7,b\n"), 2, 'two rows');
    notNull($c->get(1), 'id 1 preserved');
    notNull($c->get(7), 'id 7 preserved');
    eq($c->get(7)?->getStr('x'), 'b', 'payload of id 7');

    eq($c->fromCsv("_id,x\n0,a\n1,b\n1,c\n"), 3,
       'invalid + duplicate ids');
    isNull($c->get(0), 'id 0 never assigned');
    eq($c->count(), 5, 'all five rows present');
}

/* ------------------------------------------------------------ */
/* Shared fixtures                                               */
/* ------------------------------------------------------------ */

function test_csv_fixture_no_final_crlf(): void
{
    $db = Database::memory();
    $c = $db->collection('t');
    eq($c->importCsv(csv_fx('no_final_crlf.csv')), 2,
       'LF-only file imports');
    $a = $c->get(1);
    notNull($a, 'row1 exists');
    if ($a === null) {
        return;
    }
    eq($a->tryGetInt('a'), 1, 'row1 int');
    eq($a->getType('b'), ValType::String, 'quoted cell is a string');
    eq($a->getStr('b'), 'x', 'quoted cell value');
}

function test_csv_fixture_ragged(): void
{
    $db = Database::memory();
    $c = $db->collection('t');
    eq($c->importCsv(csv_fx('ragged_short.csv')), 2,
       'short rows pad with null');
    $r1 = $c->get(1);
    $r2 = $c->get(2);
    check($r1 !== null && $r1->getType('c') === ValType::Null,
          'row1 missing cell null');
    check($r2 !== null && $r2->getType('b') === ValType::Null,
          'row2 missing cell null');
    eq($c->importCsv(csv_fx('ragged_long.csv')), -1,
       'too many cells -> -1');
    eq($c->count(), 2, 'atomic: previous rows kept');
}

function test_csv_fixture_bom_semicolon(): void
{
    $db = Database::memory();
    $c = $db->collection('t');
    $o = new CsvOptions();
    $o->delimiter = ';';
    eq($c->importCsv(csv_fx('bom_semicolon.csv'), $o), 3,
       'BOM + semicolon file');
    $r1 = $c->get(1);
    $r2 = $c->get(2);
    $r3 = $c->get(3);
    check($r1 !== null && $r1->getStr('nom') === 'Alice', 'row1 name');
    check($r1 !== null && $r1->tryGetInt('age') === 30, 'row1 age int');
    check($r2 !== null && $r2->tryGetDbl('age') === 25.5,
          'row2 age float');
    check($r2 !== null && $r2->getStr('ville') === "\u{00AB}Paris\u{00BB}",
          'UTF-8 guillemets preserved');
    check($r3 !== null && $r3->getStr('nom') === "Chlo\u{00E9}",
          'UTF-8 name preserved');
    check($r3 !== null && $r3->getType('ville') === ValType::Null,
          'trailing empty = null');
}

function test_csv_fixture_injection_rfc4180(): void
{
    $db = Database::memory();
    $c = $db->collection('t');
    eq($c->importCsv(csv_fx('injection.csv')), 4, 'injection fixture');
    $r1 = $c->get(1);
    check($r1 !== null && $r1->getStr('name') === '=1+2',
          'formula kept verbatim on import');
    $r4 = $c->get(4);
    check($r4 !== null &&
          $r4->getStr('name') === '=HYPERLINK("http://evil","x")',
          'quoted field with quotes+commas decoded');
    check($r4 !== null && $r4->getType('score') === ValType::String &&
          $r4->getStr('score') === '=quoted-stays-string',
          'quoted formula stays a string');
    $o = new CsvOptions();
    $o->escapeFormulas = true;
    $text = $c->toCsv($o);
    check(str_contains($text, "'=1+2"), 'export escapes formulas');
    check(str_contains($text, ",-5\r\n"),
          'numeric column stays clean');

    $u = $db->collection('u');
    eq($u->importCsv(csv_fx('rfc4180.csv')), 3,
       'RFC 4180 canonical sample');
    $row1 = $u->get(1);
    $row2 = $u->get(2);
    $row3 = $u->get(3);
    check($row1 !== null && $row1->tryGetInt('year') === 1997,
          'year int');
    check($row1 !== null && $row1->tryGetDbl('price') === 3000.0,
          'price is a double');
    check($row1 !== null &&
          $row1->getStr('description') === 'ac, abs, moonroof',
          'quoted comma field');
    check($row2 !== null &&
          $row2->getStr('model') === 'Venture "Extended Edition"',
          'doubled quotes');
    check($row2 !== null &&
          $row2->getType('description') === ValType::String &&
          $row2->getStr('description') === '',
          'quoted empty stays a string');
    check($row3 !== null && $row3->tryGetInt('price') === 0,
          '0 is an int, not a float');
}

function test_csv_write_matches_reader(): void
{
    $db = Database::memory();
    $c = $db->collection('t');
    $d = new Doc();
    $d->setInt('n', 12);
    $d->setDbl('f', -0.5);
    $d->setBool('b', false);
    $d->setStr('s', 'hi,there');
    $d->setNull('empty');
    $stored = $c->insert($d);

    $path = dirname(__DIR__) . '/build/csv_roundtrip.csv';
    check($c->exportCsv($path), 'export to file');

    $db2 = Database::memory();
    $c2 = $db2->collection('t');
    eq($c2->importCsv($path), 1, 'reimport');
    $back = $c2->get($stored->getId());
    notNull($back, 'same id after roundtrip');
    if ($back === null) {
        @unlink($path);
        return;
    }
    eq($back->tryGetInt('n'), 12, 'int roundtrip');
    eqD($back->tryGetDbl('f') ?? 0.0, -0.5, 'float roundtrip');
    eq($back->tryGetBool('b'), false, 'bool roundtrip');
    eq($back->getStr('s'), 'hi,there', 'comma string roundtrip');
    eq($back->getType('empty'), ValType::Null, 'null roundtrip');
    @unlink($path);
}
