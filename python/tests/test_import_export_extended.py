"""Import/export: JSONL, CSV typing, merge/upsert/replace (TDL #18)."""

import json
import os
import tempfile

import pytest

from utinydb import UTinyDB, QueryError


def tmpf(suffix):
    fd, path = tempfile.mkstemp(suffix=suffix)
    os.close(fd)
    os.unlink(path)
    return path


class TestJsonl:
    def test_roundtrip(self):
        path = tmpf('.jsonl')
        try:
            db = UTinyDB()
            db['users'].insert({'name': 'Alice', 'age': 30})
            db['users'].insert({'name': 'Bob', 'age': 20})
            db['users'].to_jsonl(path)

            lines = open(path).read().strip().split('\n')
            assert len(lines) == 2
            assert json.loads(lines[0])['name'] == 'Alice'

            db2 = UTinyDB()
            n = db2['users'].from_jsonl(path)
            assert n == 2
            assert db2['users'].count() == 2
            # ids preserved on JSONL import
            ids = sorted(d['_id'] for d in db2['users'].all())
            assert ids == [1, 2]
        finally:
            if os.path.exists(path):
                os.unlink(path)

    def test_merge_skips_existing_ids(self):
        path = tmpf('.jsonl')
        try:
            db = UTinyDB()
            db['users'].insert({'name': 'Alice'})
            db['users'].to_jsonl(path)
            db['users'].insert({'name': 'Bob'})
            db['users'].from_jsonl(path, mode='merge')
            assert db['users'].count() == 2  # Alice not duplicated
        finally:
            if os.path.exists(path):
                os.unlink(path)

    def test_upsert_updates_existing(self):
        path = tmpf('.jsonl')
        try:
            db = UTinyDB()
            db['users'].insert({'name': 'Alice', 'age': 30})
            db['users'].to_jsonl(path)
            # modify the file: change Alice's age
            with open(path, 'w') as f:
                f.write(json.dumps({'_id': 1, 'name': 'Alice', 'age': 99}) + '\n')
            db['users'].from_jsonl(path, mode='upsert')
            assert db['users'].count() == 1
            assert db['users'].find()[0]['age'] == 99
        finally:
            if os.path.exists(path):
                os.unlink(path)

    def test_replace_clears_first(self):
        path = tmpf('.jsonl')
        try:
            db = UTinyDB()
            db['users'].insert({'name': 'Old'})
            with open(path, 'w') as f:
                f.write(json.dumps({'_id': 1, 'name': 'New'}) + '\n')
            db['users'].from_jsonl(path, mode='replace')
            assert db['users'].count() == 1
            assert db['users'].find()[0]['name'] == 'New'
        finally:
            if os.path.exists(path):
                os.unlink(path)

    def test_invalid_mode(self):
        db = UTinyDB()
        with pytest.raises(QueryError, match='invalid import mode'):
            db['users'].from_jsonl('x.jsonl', mode='bogus')

    def test_bad_jsonl_line(self):
        path = tmpf('.jsonl')
        try:
            with open(path, 'w') as f:
                f.write('{"ok": 1}\n{broken\n')
            db = UTinyDB()
            with pytest.raises(QueryError, match='line 2'):
                db['users'].from_jsonl(path)
        finally:
            os.unlink(path)

    def test_non_object_line_rejected(self):
        path = tmpf('.jsonl')
        try:
            with open(path, 'w') as f:
                f.write('[1,2]\n')
            db = UTinyDB()
            with pytest.raises(QueryError, match='not an object'):
                db['users'].from_jsonl(path)
        finally:
            os.unlink(path)


class TestCsv:
    def test_typed_roundtrip(self):
        path = tmpf('.csv')
        try:
            db = UTinyDB()
            db['users'].insert({'name': 'Alice', 'age': 30, 'score': 4.5,
                                'active': True})
            db['users'].to_csv(path)

            db2 = UTinyDB()
            db2['users'].from_csv(path)
            doc = db2['users'].find()[0]
            assert doc['name'] == 'Alice'
            assert doc['age'] == 30
            assert doc['score'] == 4.5
            assert doc['active'] is True
        finally:
            if os.path.exists(path):
                os.unlink(path)

    def test_encoding_option(self):
        path = tmpf('.csv')
        try:
            db = UTinyDB()
            db['users'].insert({'name': 'Hélère'})
            db['users'].to_csv(path, encoding='utf-8')
            db2 = UTinyDB()
            db2['users'].from_csv(path, encoding='utf-8')
            assert db2['users'].find()[0]['name'] == 'Hélère'
        finally:
            if os.path.exists(path):
                os.unlink(path)

    def test_csv_modes(self):
        path = tmpf('.csv')
        try:
            db = UTinyDB()
            db['users'].insert({'name': 'Alice', 'age': 30})
            db['users'].to_csv(path)
            db['users'].insert({'name': 'Bob', 'age': 20})
            db['users'].from_csv(path, mode='merge')
            assert db['users'].count() == 2

            db['users'].from_csv(path, mode='replace')
            assert db['users'].count() == 1
            assert db['users'].find()[0]['name'] == 'Alice'
        finally:
            if os.path.exists(path):
                os.unlink(path)


class TestDbImportExport:
    def test_export_includes_meta(self):
        path = tmpf('.json')
        try:
            db = UTinyDB()
            db['users'].create_index('name')
            db['users'].insert({'name': 'Alice'})
            db.export_to(path)
            data = json.load(open(path))
            assert data['_meta']['version'] == 1
            assert data['_meta']['indexes']['users'][0]['fields'] == ['name']
        finally:
            os.unlink(path)

    def test_import_merge_mode(self):
        src = tmpf('.json')
        try:
            a = UTinyDB()
            a['users'].insert({'name': 'Alice'})   # _id 1
            a['users'].insert({'name': 'Zoe'})     # _id 2
            a.export_to(src)

            b = UTinyDB()
            b['users'].insert({'name': 'Bob'})     # _id 1 → conflicts with Alice
            b.import_from(src, mode='merge')
            names = sorted(d['name'] for d in b['users'].all())
            # existing _id kept (Bob), new _id added (Zoe), Alice skipped
            assert names == ['Bob', 'Zoe']
        finally:
            os.unlink(src)

    def test_import_replace_mode(self):
        src = tmpf('.json')
        try:
            a = UTinyDB()
            a['users'].insert({'name': 'Alice'})
            a.export_to(src)

            b = UTinyDB()
            b['users'].insert({'name': 'Bob'})
            b.import_from(src, replace=True)  # legacy kwarg
            names = [d['name'] for d in b['users'].all()]
            assert names == ['Alice']
        finally:
            os.unlink(src)

    def test_import_upsert_mode(self):
        src = tmpf('.json')
        try:
            a = UTinyDB()
            a['users'].insert({'name': 'Alice', 'age': 30})  # _id 1
            a.export_to(src)

            b = UTinyDB()
            b['users'].insert({'name': 'Alice', 'age': 99})  # also _id 1
            b.import_from(src, mode='upsert')
            # same _id → updated from source (age 30 wins)
            assert b['users'].count() == 1
            assert b['users'].find()[0]['age'] == 30
        finally:
            os.unlink(src)

    def test_import_ignores_incoming_meta(self):
        src = tmpf('.json')
        try:
            a = UTinyDB()
            a['users'].insert({'name': 'Alice'})
            a.export_to(src)
            b = UTinyDB()
            b['users'].create_index('name')
            b.import_from(src)
            # b keeps its own meta/indexes
            assert b['users'].indexes() == [{'field': 'name', 'unique': False}]
        finally:
            os.unlink(src)

    def test_dumps_loads(self):
        db = UTinyDB()
        db['users'].insert({'name': 'Alice'})
        blob = db.dumps()
        db2 = UTinyDB()
        db2.loads(blob)
        assert db2['users'].count() == 1
