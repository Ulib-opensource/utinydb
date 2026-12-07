"""Migrations, file format _meta, _id policy (TDL #3, #12, #13, #14, #15)."""

import json
import os
import tempfile

import pytest

from utinydb import UTinyDB, SerializationError, UTinyDBError, QueryError


def tmp_json(content=None):
    fd, path = tempfile.mkstemp(suffix='.json')
    os.close(fd)
    if content is None:
        os.unlink(path)
    else:
        with open(path, 'w') as f:
            f.write(content)
    return path


class TestFileFormat:
    def test_meta_written_on_save(self):
        path = tmp_json()
        try:
            db = UTinyDB(path)
            db['users'].insert({'name': 'A'})
            db.close()
            data = json.load(open(path))
            assert data['_meta']['version'] == 1
            assert data['_meta']['indexes'] == {}
            assert 'users' in data
        finally:
            os.unlink(path)

    def test_legacy_file_without_meta_loads(self):
        path = tmp_json(json.dumps({'users': [{'_id': 1, 'name': 'A'}]}))
        try:
            db = UTinyDB(path)
            assert db.version == 1
            assert db['users'].count() == 1
            db.close()
        finally:
            os.unlink(path)

    def test_reserved_table_name_rejected(self):
        db = UTinyDB()
        with pytest.raises(QueryError, match='reserved'):
            db.collection('_meta')

    def test_root_must_be_object(self):
        path = tmp_json('[1,2]')
        try:
            with pytest.raises(SerializationError):
                UTinyDB(path)
        finally:
            os.unlink(path)

    def test_table_must_be_list(self):
        path = tmp_json(json.dumps({'users': {'not': 'a list'}}))
        try:
            with pytest.raises(SerializationError, match='must be a list'):
                UTinyDB(path)
        finally:
            os.unlink(path)

    def test_doc_must_be_object(self):
        path = tmp_json(json.dumps({'users': [1, 2, 3]}))
        try:
            with pytest.raises(SerializationError, match='must be an object'):
                UTinyDB(path)
        finally:
            os.unlink(path)

    def test_newer_format_rejected(self):
        path = tmp_json(json.dumps({
            '_meta': {'version': 99},
            'users': [],
        }))
        try:
            with pytest.raises(SerializationError, match='newer'):
                UTinyDB(path)
        finally:
            os.unlink(path)

    def test_dumps_loads_roundtrip(self):
        db = UTinyDB()
        db['users'].insert({'name': 'A'})
        blob = db.dumps()
        assert json.loads(blob)['_meta']['version'] == 1
        db2 = UTinyDB()
        db2.loads(blob)
        assert db2['users'].count() == 1


class TestIdPolicy:
    def test_missing_id_repaired(self):
        path = tmp_json(json.dumps({'users': [{'name': 'A'}, {'name': 'B'}]}))
        try:
            db = UTinyDB(path)
            ids = [d['_id'] for d in db['users'].all()]
            assert len(set(ids)) == 2
            db.close()
        finally:
            os.unlink(path)

    def test_duplicate_id_rejected(self):
        path = tmp_json(json.dumps(
            {'users': [{'_id': 1, 'name': 'A'}, {'_id': 1, 'name': 'B'}]}
        ))
        try:
            with pytest.raises(SerializationError, match='duplicate _id'):
                UTinyDB(path)
        finally:
            os.unlink(path)

    def test_non_positive_id_rejected(self):
        path = tmp_json(json.dumps({'users': [{'_id': 0, 'name': 'A'}]}))
        try:
            with pytest.raises(SerializationError, match='positive'):
                UTinyDB(path)
        finally:
            os.unlink(path)

    def test_bool_id_rejected(self):
        path = tmp_json(json.dumps({'users': [{'_id': True, 'name': 'A'}]}))
        try:
            with pytest.raises(SerializationError, match='positive'):
                UTinyDB(path)
        finally:
            os.unlink(path)

    def test_next_id_continuity_after_reload(self):
        path = tmp_json()
        try:
            db = UTinyDB(path)
            db['users'].insert({'name': 'A'})  # _id 1
            db['users'].insert({'name': 'B'})  # _id 2
            db['users'].delete({'name': 'B'})
            # within a session, deleted ids are never reused
            doc = db['users'].insert({'name': 'C'})
            assert doc['_id'] == 3
            db.close()

            # after reload, next_id = max(_id) + 1 (documented policy)
            db2 = UTinyDB(path)
            doc = db2['users'].insert({'name': 'D'})
            assert doc['_id'] == 4
            db2['users'].delete({'name': 'D'})
            doc = db2['users'].insert({'name': 'E'})
            assert doc['_id'] == 5  # still no reuse within the session
            db2.close()
        finally:
            os.unlink(path)

    def test_next_id_after_manual_high_id(self):
        path = tmp_json(json.dumps({'users': [{'_id': 100, 'name': 'A'}]}))
        try:
            db = UTinyDB(path)
            doc = db['users'].insert({'name': 'B'})
            assert doc['_id'] == 101
            db.close()
        finally:
            os.unlink(path)

    def test_update_cannot_change_id(self):
        db = UTinyDB()
        u = db['users']
        u.insert({'name': 'A'})
        with pytest.raises(QueryError, match='_id is immutable'):
            u.update({'name': 'A'}, {'_id': 99})

    def test_ops_cannot_change_id(self):
        from utinydb import ops
        db = UTinyDB()
        u = db['users']
        u.insert({'name': 'A'})
        with pytest.raises(QueryError, match='_id is immutable'):
            u.update({'name': 'A'}, ops.set('_id', 99))
        with pytest.raises(QueryError, match='_id is immutable'):
            u.update({'name': 'A'}, ops.rename_field('name', '_id'))

    def test_sql_update_cannot_change_id(self):
        db = UTinyDB()
        db['users'].insert({'name': 'A'})
        from utinydb import SQLError
        with pytest.raises(SQLError, match='_id'):
            db.sql("UPDATE users SET _id = 99 WHERE name = 'A'")

    def test_insert_user_id_ignored(self):
        db = UTinyDB()
        doc = db['users'].insert({'_id': 7, 'name': 'A'})
        assert doc['_id'] == 1
        assert db['users'].get(7) is None


class TestMigrations:
    def test_version_property(self):
        db = UTinyDB()
        assert db.version == 1
        assert UTinyDB.FORMAT_VERSION == 1

    def test_one_shot_migrate(self):
        db = UTinyDB()
        db['users'].insert({'name': 'A'})

        def to_v2(data):
            for docs in data.values():
                for doc in docs:
                    doc['migrated'] = True

        assert db.migrate(2, to_v2) == 2
        assert db.version == 2
        assert db['users'].find()[0]['migrated'] is True

    def test_registered_migration_chain(self):
        db = UTinyDB()
        db['users'].insert({'name': 'A'})

        @UTinyDB.migration(1, 2)
        def _v2(data):
            for doc in data.get('users', []):
                doc['step'] = 2

        @UTinyDB.migration(2, 3)
        def _v3(data):
            for doc in data.get('users', []):
                doc['step'] = 3

        try:
            assert db.migrate(3) == 3
            assert db['users'].find()[0]['step'] == 3
        finally:
            UTinyDB._migrations.pop(1, None)
            UTinyDB._migrations.pop(2, None)

    def test_migrate_downwards_rejected(self):
        db = UTinyDB()
        with pytest.raises(UTinyDBError, match='downwards'):
            db.migrate(0)

    def test_missing_migration_link(self):
        db = UTinyDB()
        with pytest.raises(UTinyDBError, match='no migration registered'):
            db.migrate(5)

    def test_auto_migrate_on_open(self):
        path = tmp_json()
        try:
            db = UTinyDB(path)
            db['users'].insert({'name': 'A'})
            db.close()

            class V2DB(UTinyDB):
                FORMAT_VERSION = 2

            @V2DB.migration(1, 2)
            def _auto(data):
                for doc in data.get('users', []):
                    doc['v2'] = True

            db2 = V2DB(path, auto_migrate=True)
            assert db2.version == 2
            assert db2['users'].find()[0]['v2'] is True
            db2.close()
        finally:
            UTinyDB._migrations.pop(1, None)
            if os.path.exists(path):
                os.unlink(path)

    def test_migration_persists_version(self):
        path = tmp_json()
        try:
            db = UTinyDB(path)
            db['users'].insert({'name': 'A'})
            db.migrate(2, lambda data: None)
            db.close()
            data = json.load(open(path))
            assert data['_meta']['version'] == 2
        finally:
            os.unlink(path)
