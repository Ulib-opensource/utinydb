"""Optional schema validation and constraints (TDL #10, #11)."""

import pytest

from utinydb import UTinyDB, ConstraintError, UniqueError, QueryError


@pytest.fixture
def db():
    return UTinyDB()


class TestSchema:
    def test_required(self, db):
        users = db['users']
        users.schema({'name': {'type': str, 'required': True}})
        users.insert({'name': 'Alice'})
        with pytest.raises(ConstraintError, match='required'):
            users.insert({'age': 30})

    def test_type(self, db):
        users = db['users']
        users.schema({'age': int})
        users.insert({'age': 30})
        with pytest.raises(ConstraintError, match='expects int'):
            users.insert({'age': 'old'})

    def test_bool_not_accepted_for_int(self, db):
        users = db['users']
        users.schema({'age': int})
        with pytest.raises(ConstraintError):
            users.insert({'age': True})

    def test_int_accepted_for_float_field(self, db):
        users = db['users']
        users.schema({'score': float})
        users.insert({'score': 5})  # int OK for float field
        assert users.count() == 1

    def test_allowed_values(self, db):
        users = db['users']
        users.schema({'role': {'in': ['admin', 'user']}})
        users.insert({'role': 'admin'})
        with pytest.raises(ConstraintError, match='not in allowed list'):
            users.insert({'role': 'god'})

    def test_default_applied_on_insert(self, db):
        users = db['users']
        users.schema({'plan': {'type': str, 'default': 'free'}})
        doc = users.insert({'name': 'A'})
        assert doc['plan'] == 'free'

    def test_default_not_applied_on_update(self, db):
        users = db['users']
        users.insert({'name': 'A'})  # inserted before the schema exists
        users.schema({'plan': {'type': str, 'default': 'free'}})
        users.update({'name': 'A'}, {'name': 'B'})
        # update never back-fills defaults
        assert 'plan' not in users.find_one({'name': 'B'})

    def test_check_function(self, db):
        users = db['users']
        users.schema({'age': {'type': int, 'check': lambda v: 0 <= v <= 150}})
        users.insert({'age': 30})
        with pytest.raises(ConstraintError, match='failed check'):
            users.insert({'age': 999})

    def test_validation_on_update(self, db):
        users = db['users']
        users.schema({'age': int})
        users.insert({'age': 30})
        with pytest.raises(ConstraintError):
            users.update({'age': 30}, {'age': 'nope'})

    def test_failed_update_leaves_doc_intact(self, db):
        users = db['users']
        users.schema({'age': int})
        users.insert({'name': 'A', 'age': 30})
        with pytest.raises(ConstraintError):
            users.update({'name': 'A'}, {'age': 'bad'})
        doc = users.find_one({'name': 'A'})
        assert doc['age'] == 30  # unchanged — no half-applied update

    def test_schema_is_session_level(self, db):
        users = db['users']
        users.schema({'age': {'type': int, 'required': True}})
        users.insert({'age': 30})
        # schema not persisted: new db instance has no schema
        users2 = db.collection('users')  # same session still has it
        assert users2.schema_fields() == ['age']

    def test_bad_default_rejected(self, db):
        users = db['users']
        with pytest.raises(QueryError):
            users.schema({'age': {'type': int, 'default': 'not-int'}})


class TestUniqueConstraint:
    def test_unique_index_violation(self, db):
        users = db['users']
        users.create_unique_index('email')
        users.insert({'email': 'a@b.c'})
        with pytest.raises(UniqueError):
            users.insert({'email': 'a@b.c'})

    def test_unique_is_constraint_error(self):
        assert issubclass(UniqueError, ConstraintError)

    def test_unique_index_on_existing_data(self, db):
        users = db['users']
        users.insert({'email': 'a@b.c'})
        users.insert({'email': 'a@b.c'})  # duplicate already in data
        with pytest.raises(UniqueError):
            users.create_unique_index('email')

    def test_unique_survives_reload(self, db):
        import os
        import tempfile
        fd, path = tempfile.mkstemp(suffix='.json')
        os.close(fd)
        os.unlink(path)
        try:
            db1 = UTinyDB(path)
            db1['users'].create_unique_index('email')
            db1['users'].insert({'email': 'a@b.c'})
            db1.close()

            db2 = UTinyDB(path)
            idxs = db2['users'].indexes()
            assert idxs == [{'field': 'email', 'unique': True}]
            with pytest.raises(UniqueError):
                db2['users'].insert({'email': 'a@b.c'})
            db2.close()
        finally:
            if os.path.exists(path):
                os.unlink(path)

    def test_manual_unique_violation_detected_on_reload(self, db):
        import json
        import os
        import tempfile
        fd, path = tempfile.mkstemp(suffix='.json')
        os.close(fd)
        os.unlink(path)
        try:
            db1 = UTinyDB(path)
            db1['users'].create_unique_index('email')
            db1['users'].insert({'email': 'a@b.c'})
            db1['users'].insert({'email': 'd@e.f'})
            db1.close()

            # hand-edit: make both emails equal
            data = json.load(open(path))
            data['users'][1]['email'] = 'a@b.c'
            with open(path, 'w') as f:
                json.dump(data, f)

            with pytest.raises(UniqueError):
                UTinyDB(path)
        finally:
            if os.path.exists(path):
                os.unlink(path)


class TestForeignKey:
    def test_fk_ok(self, db):
        db['teams'].insert({'code': 't1'})
        players = db['players']
        players.foreign_key('team', 'teams', 'code')
        players.insert({'name': 'P', 'team': 't1'})
        assert players.count() == 1

    def test_fk_missing_ref(self, db):
        db['teams'].insert({'code': 't1'})
        players = db['players']
        players.foreign_key('team', 'teams', 'code')
        with pytest.raises(ConstraintError, match='foreign key'):
            players.insert({'name': 'P', 'team': 'nope'})

    def test_fk_none_allowed(self, db):
        players = db['players']
        players.foreign_key('team', 'teams', 'code')
        players.insert({'name': 'P'})  # None/absent → no check
        assert players.count() == 1

    def test_fk_default_refs_id(self, db):
        team = db['teams'].insert({'code': 't1'})
        players = db['players']
        players.foreign_key('team_id', 'teams')
        players.insert({'name': 'P', 'team_id': team['_id']})
        with pytest.raises(ConstraintError):
            players.insert({'name': 'Q', 'team_id': 9999})

    def test_fk_validated_on_update(self, db):
        db['teams'].insert({'code': 't1'})
        players = db['players']
        players.foreign_key('team', 'teams', 'code')
        p = players.insert({'name': 'P', 'team': 't1'})
        with pytest.raises(ConstraintError):
            players.update_by_id(p['_id'], {'team': 'ghost'})
