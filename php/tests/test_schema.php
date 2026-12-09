<?php
declare(strict_types=1);

/**
 * Schema validation + light foreign keys
 * (python test_schema_constraints.py parity).
 *
 * Violations raise ConstraintError (python ConstraintError); a bad
 * default at declaration raises InvalidArgumentException
 * (python QueryError).
 */

use UtinyDB\Collection;
use UtinyDB\ConstraintError;
use UtinyDB\Database;
use UtinyDB\Doc;

function test_schema_required(): void
{
    $db = Database::memory();
    $users = $db->collection('users');
    $users->schema([
        'name' => ['type' => 'str', 'required' => true],
    ]);

    $in = new Doc();
    $in->setStr('name', 'Alice');
    $users->insert($in);

    $bad = new Doc();
    $bad->setInt('age', 30);
    $threw = false;
    try {
        $users->insert($bad);
    } catch (ConstraintError $e) {
        $threw = true;
    }
    check($threw, 'missing required field rejected');
    eq($users->count(), 1, 'only Alice stored');
}

function test_schema_type(): void
{
    $db = Database::memory();
    $users = $db->collection('users');
    $users->schema(['age' => 'int']);

    $in = new Doc();
    $in->setInt('age', 30);
    $users->insert($in);

    $bad = new Doc();
    $bad->setStr('age', 'old');
    $threw = false;
    try {
        $users->insert($bad);
    } catch (ConstraintError $e) {
        $threw = true;
    }
    check($threw, 'wrong type rejected');
}

function test_schema_bool_not_accepted_for_int(): void
{
    $db = Database::memory();
    $users = $db->collection('users');
    $users->schema(['age' => 'int']);

    $bad = new Doc();
    $bad->setBool('age', true);
    $threw = false;
    try {
        $users->insert($bad);
    } catch (ConstraintError $e) {
        $threw = true;
    }
    check($threw, 'bool rejected for int field');
}

function test_schema_int_accepted_for_float_field(): void
{
    $db = Database::memory();
    $users = $db->collection('users');
    $users->schema(['score' => 'float']);

    $in = new Doc();
    $in->setInt('score', 5);        /* int OK for a float field */
    $users->insert($in);
    eq($users->count(), 1, 'int accepted for float field');
}

function test_schema_allowed_values(): void
{
    $db = Database::memory();
    $users = $db->collection('users');
    $users->schema(['role' => ['in' => ['admin', 'user']]]);

    $in = new Doc();
    $in->setStr('role', 'admin');
    $users->insert($in);

    $bad = new Doc();
    $bad->setStr('role', 'god');
    $threw = false;
    try {
        $users->insert($bad);
    } catch (ConstraintError $e) {
        $threw = true;
    }
    check($threw, 'value outside in-list rejected');
}

function test_schema_default_applied_on_insert(): void
{
    $db = Database::memory();
    $users = $db->collection('users');
    $users->schema([
        'plan' => ['type' => 'str', 'default' => 'free'],
    ]);

    $in = new Doc();
    $in->setStr('name', 'A');
    $out = $users->insert($in);
    eq($out->getStr('plan'), 'free', 'default applied on insert');
}

function test_schema_default_not_applied_on_update(): void
{
    $db = Database::memory();
    $users = $db->collection('users');

    $in = new Doc();
    $in->setStr('name', 'A');
    $users->insert($in);            /* before the schema exists */

    $users->schema([
        'plan' => ['type' => 'str', 'default' => 'free'],
    ]);

    $q = new Doc();
    $q->setStr('name', 'A');
    $p = new Doc();
    $p->setStr('name', 'B');
    $users->update($q, $p);

    $q2 = new Doc();
    $q2->setStr('name', 'B');
    $r = $users->findOne($q2);
    check($r !== null, 'updated doc found');
    check(!$r->has('plan'), 'update never back-fills defaults');
}

function test_schema_check_function(): void
{
    $db = Database::memory();
    $users = $db->collection('users');
    $users->schema([
        'age' => [
            'type' => 'int',
            'check' => static fn($v): bool => $v >= 0 && $v <= 150,
        ],
    ]);

    $in = new Doc();
    $in->setInt('age', 30);
    $users->insert($in);

    $bad = new Doc();
    $bad->setInt('age', 999);
    $threw = false;
    try {
        $users->insert($bad);
    } catch (ConstraintError $e) {
        $threw = true;
    }
    check($threw, 'failed check rejected');
}

function test_schema_validation_on_update(): void
{
    $db = Database::memory();
    $users = $db->collection('users');
    $users->schema(['age' => 'int']);

    $in = new Doc();
    $in->setInt('age', 30);
    $users->insert($in);

    $q = new Doc();
    $q->setInt('age', 30);
    $p = new Doc();
    $p->setStr('age', 'nope');
    $threw = false;
    try {
        $users->update($q, $p);
    } catch (ConstraintError $e) {
        $threw = true;
    }
    check($threw, 'invalid update rejected');
}

function test_schema_failed_update_leaves_doc_intact(): void
{
    $db = Database::memory();
    $users = $db->collection('users');
    $users->schema(['age' => 'int']);

    $in = new Doc();
    $in->setStr('name', 'A');
    $in->setInt('age', 30);
    $users->insert($in);

    $q = new Doc();
    $q->setStr('name', 'A');
    $p = new Doc();
    $p->setStr('age', 'bad');
    $threw = false;
    try {
        $users->update($q, $p);
    } catch (ConstraintError $e) {
        $threw = true;
    }
    check($threw, 'invalid update rejected');

    $q2 = new Doc();
    $q2->setStr('name', 'A');
    $r = $users->findOne($q2);
    check($r !== null, 'doc still there');
    eq($r->getInt('age'), 30,
        'doc unchanged — no half-applied update');
}

function test_schema_is_session_level(): void
{
    $db = Database::memory();
    $users = $db->collection('users');
    $users->schema(['age' => ['type' => 'int', 'required' => true]]);

    eq(count($users->schemaFields()), 1, 'one field');
    eq($users->schemaFields()[0], 'age', 'field name');

    /* same session, same object — schema still there */
    $again = $db->collection('users');
    check($again === $users, 'same collection object');
    eq(count($again->schemaFields()), 1, 'schema kept');
}

function test_schema_bad_default_rejected(): void
{
    $db = Database::memory();
    $users = $db->collection('users');
    $threw = false;
    try {
        $users->schema([
            'age' => ['type' => 'int', 'default' => 'not-int'],
        ]);
    } catch (InvalidArgumentException $e) {
        $threw = true;
    }
    check($threw, 'bad default rejected (python QueryError)');
}

function test_schema_fk_ok(): void
{
    $db = Database::memory();
    $t = new Doc();
    $t->setStr('code', 't1');
    $db->collection('teams')->insert($t);

    $players = $db->collection('players');
    $players->foreignKey('team', 'teams', 'code');

    $p = new Doc();
    $p->setStr('name', 'P');
    $p->setStr('team', 't1');
    $players->insert($p);
    eq($players->count(), 1, 'FK satisfied');
}

function test_schema_fk_missing_ref(): void
{
    $db = Database::memory();
    $t = new Doc();
    $t->setStr('code', 't1');
    $db->collection('teams')->insert($t);

    $players = $db->collection('players');
    $players->foreignKey('team', 'teams', 'code');

    $p = new Doc();
    $p->setStr('name', 'P');
    $p->setStr('team', 'nope');
    $threw = false;
    try {
        $players->insert($p);
    } catch (ConstraintError $e) {
        $threw = true;
    }
    check($threw, 'dangling FK rejected');
}

function test_schema_fk_none_allowed(): void
{
    $db = Database::memory();
    $players = $db->collection('players');
    $players->foreignKey('team', 'teams', 'code');

    $p = new Doc();
    $p->setStr('name', 'P');
    $players->insert($p);           /* missing field -> no check */
    eq($players->count(), 1, 'absent FK field allowed');
}

function test_schema_fk_default_refs_id(): void
{
    $db = Database::memory();
    $t = new Doc();
    $t->setStr('code', 't1');
    $team = $db->collection('teams')->insert($t);
    $teamId = $team->getId();

    $players = $db->collection('players');
    $players->foreignKey('team_id', 'teams');   /* refs _id */

    $p = new Doc();
    $p->setStr('name', 'P');
    $p->setInt('team_id', $teamId);
    $players->insert($p);

    $bad = new Doc();
    $bad->setStr('name', 'Q');
    $bad->setInt('team_id', 9999);
    $threw = false;
    try {
        $players->insert($bad);
    } catch (ConstraintError $e) {
        $threw = true;
    }
    check($threw, 'unknown _id rejected');
}

function test_schema_fk_validated_on_update(): void
{
    $db = Database::memory();
    $t = new Doc();
    $t->setStr('code', 't1');
    $db->collection('teams')->insert($t);

    $players = $db->collection('players');
    $players->foreignKey('team', 'teams', 'code');

    $p = new Doc();
    $p->setStr('name', 'P');
    $p->setStr('team', 't1');
    $ins = $players->insert($p);

    $upd = new Doc();
    $upd->setStr('team', 'ghost');
    $threw = false;
    try {
        $players->updateById($ins->getId(), $upd);
    } catch (ConstraintError $e) {
        $threw = true;
    }
    check($threw, 'FK validated on update');
}
