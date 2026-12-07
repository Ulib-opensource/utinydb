"""Tests for hooks/middleware."""

import pytest
from utinydb import UTinyDB


@pytest.fixture
def db():
    return UTinyDB()


class TestHooks:
    def test_before_insert(self, db):
        users = db['users']

        @users.before('insert')
        def add_status(doc):
            doc['status'] = 'active'
            return doc

        doc = users.insert({'name': 'Alice'})
        assert doc['status'] == 'active'

    def test_after_insert(self, db):
        users = db['users']
        log = []

        @users.after('insert')
        def log_insert(doc):
            log.append(doc['name'])

        users.insert({'name': 'Alice'})
        assert log == ['Alice']

    def test_before_update(self, db):
        users = db['users']
        updated = []

        @users.before('update')
        def track(data):
            updated.append(True)
            return data

        users.insert({'name': 'Alice', 'age': 25})
        users.update({'name': 'Alice'}, {'age': 26})
        assert len(updated) == 1

    def test_validation_reject(self, db):
        users = db['users']

        @users.before('insert')
        def validate(doc):
            if 'name' not in doc:
                raise ValueError("name is required")
            return doc

        with pytest.raises(ValueError, match="name is required"):
            users.insert({'age': 25})

        assert users.count() == 0
