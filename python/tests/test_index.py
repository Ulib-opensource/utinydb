"""Tests for index management."""

import pytest
from utinydb import UTinyDB, UniqueError, where


@pytest.fixture
def db():
    d = UTinyDB()
    u = d['users']
    u.insert({'name': 'Alice', 'age': 25, 'email': 'a@mail.com'})
    u.insert({'name': 'Bob', 'age': 30, 'email': 'b@mail.com'})
    return d


class TestIndex:
    def test_create_index(self, db):
        users = db['users']
        users.create_index('email')
        assert len(users.indexes()) == 1

    def test_index_find(self, db):
        users = db['users']
        users.create_index('email')
        results = users.find({'email': 'a@mail.com'})
        assert len(results) == 1
        assert results[0]['name'] == 'Alice'

    def test_unique_index(self, db):
        users = db['users']
        users.create_unique_index('email')
        with pytest.raises(UniqueError):
            users.insert({'name': 'Charlie', 'email': 'a@mail.com'})

    def test_drop_index(self, db):
        users = db['users']
        users.create_index('email')
        users.drop_index('email')
        assert len(users.indexes()) == 0

    def test_composite_index(self, db):
        users = db['users']
        users.create_index(['name', 'age'])
        assert len(users.indexes()) == 1

    def test_index_same_results(self, db):
        users = db['users']
        # Without index
        r1 = users.find({'email': 'a@mail.com'})
        # With index
        users.create_index('email')
        r2 = users.find({'email': 'a@mail.com'})
        assert len(r1) == len(r2)
        assert r1[0]['name'] == r2[0]['name']
