"""Tests for import/export and persistence."""

import json
import os
import tempfile
import pytest
from datetime import datetime, date
from decimal import Decimal
from utinydb import UTinyDB


class TestPersistence:
    def test_auto_save(self):
        with tempfile.NamedTemporaryFile(suffix='.json', delete=False) as f:
            path = f.name
        try:
            db = UTinyDB(path)
            db['users'].insert({'name': 'Alice'})
            db.close()

            with open(path) as f:
                data = json.load(f)
            assert 'users' in data
            assert len(data['users']) == 1
        finally:
            os.unlink(path)

    def test_no_auto_save(self):
        with tempfile.NamedTemporaryFile(suffix='.json', delete=False) as f:
            path = f.name
        try:
            db = UTinyDB(path, auto_save=False)
            db['users'].insert({'name': 'Alice'})
            # File should not be updated yet
            with open(path) as f:
                content = f.read().strip()
            assert content == '' or content == '{}'

            db.save()
            with open(path) as f:
                data = json.load(f)
            assert len(data['users']) == 1
        finally:
            os.unlink(path)

    def test_reload(self):
        with tempfile.NamedTemporaryFile(suffix='.json', delete=False) as f:
            path = f.name
        try:
            db = UTinyDB(path)
            db['users'].insert({'name': 'Alice'})
            db.close()

            # Modify file manually
            with open(path) as f:
                data = json.load(f)
            data['users'].append({'_id': 99, 'name': 'Manual'})
            with open(path, 'w') as f:
                json.dump(data, f)

            db2 = UTinyDB(path)
            assert db2['users'].count() == 2
            db2.close()
        finally:
            os.unlink(path)

    def test_backup(self):
        with tempfile.NamedTemporaryFile(suffix='.json', delete=False) as f:
            path = f.name
        try:
            # Create initial file
            with open(path, 'w') as f:
                json.dump({}, f)

            db = UTinyDB(path, backup=True)
            db['users'].insert({'name': 'Alice'})
            db.close()
            assert os.path.exists(path + '.bak')
        finally:
            os.unlink(path)
            if os.path.exists(path + '.bak'):
                os.unlink(path + '.bak')

    def test_pretty(self):
        with tempfile.NamedTemporaryFile(suffix='.json', delete=False) as f:
            path = f.name
        try:
            db = UTinyDB(path, pretty=True)
            db['users'].insert({'name': 'Alice'})
            db.close()
            with open(path) as f:
                content = f.read()
            assert '\n' in content
        finally:
            os.unlink(path)

    def test_compact(self):
        with tempfile.NamedTemporaryFile(suffix='.json', delete=False) as f:
            path = f.name
        try:
            db = UTinyDB(path, pretty=False)
            db['users'].insert({'name': 'Alice'})
            db.close()
            with open(path) as f:
                content = f.read()
            assert '\n' not in content
        finally:
            os.unlink(path)

    def test_in_memory(self):
        db = UTinyDB()
        db['users'].insert({'name': 'Alice'})
        assert db['users'].count() == 1


class TestSpecialTypes:
    def test_datetime(self):
        with tempfile.NamedTemporaryFile(suffix='.json', delete=False) as f:
            path = f.name
        try:
            db = UTinyDB(path)
            now = datetime(2026, 3, 2, 14, 30, 15)
            db['users'].insert({'name': 'Alice', 'created': now})
            db.close()

            db2 = UTinyDB(path)
            doc = db2['users'].find_one({'name': 'Alice'})
            assert isinstance(doc['created'], datetime)
            assert doc['created'] == now
            db2.close()
        finally:
            os.unlink(path)

    def test_bytes(self):
        with tempfile.NamedTemporaryFile(suffix='.json', delete=False) as f:
            path = f.name
        try:
            db = UTinyDB(path)
            db['data'].insert({'name': 'test', 'blob': b'\x89PNG'})
            db.close()

            db2 = UTinyDB(path)
            doc = db2['data'].find_one({'name': 'test'})
            assert isinstance(doc['blob'], bytes)
            assert doc['blob'] == b'\x89PNG'
            db2.close()
        finally:
            os.unlink(path)

    def test_set(self):
        with tempfile.NamedTemporaryFile(suffix='.json', delete=False) as f:
            path = f.name
        try:
            db = UTinyDB(path)
            db['users'].insert({'name': 'Alice', 'tags': {'vip', 'premium'}})
            db.close()

            db2 = UTinyDB(path)
            doc = db2['users'].find_one({'name': 'Alice'})
            assert isinstance(doc['tags'], set)
            assert doc['tags'] == {'vip', 'premium'}
            db2.close()
        finally:
            os.unlink(path)

    def test_decimal(self):
        with tempfile.NamedTemporaryFile(suffix='.json', delete=False) as f:
            path = f.name
        try:
            db = UTinyDB(path)
            db['prices'].insert({'item': 'A', 'price': Decimal('19.99')})
            db.close()

            db2 = UTinyDB(path)
            doc = db2['prices'].find_one({'item': 'A'})
            assert isinstance(doc['price'], Decimal)
            assert doc['price'] == Decimal('19.99')
            db2.close()
        finally:
            os.unlink(path)


class TestExportImport:
    def test_export_to(self):
        with tempfile.NamedTemporaryFile(suffix='.json', delete=False) as f:
            path = f.name
        try:
            db = UTinyDB()
            db['users'].insert({'name': 'Alice'})
            db.export_to(path)

            with open(path) as f:
                data = json.load(f)
            assert 'users' in data
        finally:
            os.unlink(path)

    def test_to_csv(self):
        with tempfile.NamedTemporaryFile(suffix='.csv', delete=False) as f:
            path = f.name
        try:
            db = UTinyDB()
            db['users'].insert({'name': 'Alice', 'age': 25})
            db['users'].insert({'name': 'Bob', 'age': 30})
            db['users'].to_csv(path)

            with open(path) as f:
                content = f.read()
            assert 'Alice' in content
            assert 'Bob' in content
        finally:
            os.unlink(path)

    def test_to_list(self):
        db = UTinyDB()
        db['users'].insert({'name': 'Alice'})
        data = db['users'].to_list()
        assert len(data) == 1
        assert data[0]['name'] == 'Alice'

    def test_from_list(self):
        db = UTinyDB()
        users = db['users']
        users.from_list([
            {'name': 'Alice', 'age': 25},
            {'name': 'Bob', 'age': 30},
        ])
        assert users.count() == 2

    def test_size(self):
        with tempfile.NamedTemporaryFile(suffix='.json', delete=False) as f:
            path = f.name
        try:
            db = UTinyDB(path)
            db['users'].insert({'name': 'Alice'})
            db.close()
            db2 = UTinyDB(path)
            assert db2.size() > 0
            db2.close()
        finally:
            os.unlink(path)
