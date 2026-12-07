"""Tests for CRUD operations with dict syntax."""

import os
import tempfile
import pytest
from utinydb import UTinyDB, where


@pytest.fixture
def db():
    d = UTinyDB()
    return d


@pytest.fixture
def users(db):
    u = db['users']
    u.insert({'name': 'Alice', 'age': 25, 'role': 'admin'})
    u.insert({'name': 'Bob', 'age': 30, 'role': 'user'})
    u.insert({'name': 'Charlie', 'age': 22, 'role': 'user'})
    return u


class TestInsert:
    def test_insert_simple(self, db):
        users = db['users']
        doc = users.insert({'name': 'Alice'})
        assert doc['_id'] == 1
        assert doc['name'] == 'Alice'

    def test_insert_auto_id(self, db):
        users = db['users']
        d1 = users.insert({'name': 'A'})
        d2 = users.insert({'name': 'B'})
        assert d1['_id'] != d2['_id']

    def test_insert_many(self, db):
        users = db['users']
        docs = users.insert_many([
            {'name': 'A'},
            {'name': 'B'},
            {'name': 'C'},
        ])
        assert len(docs) == 3
        ids = {d['_id'] for d in docs}
        assert len(ids) == 3

    def test_insert_nested(self, db):
        users = db['users']
        doc = users.insert({
            'name': 'Eve',
            'address': {'city': 'Paris', 'zip': '75001'},
            'tags': ['vip', 'premium'],
        })
        assert doc['address']['city'] == 'Paris'
        assert 'vip' in doc['tags']


class TestFind:
    def test_find_all(self, users):
        assert len(users.find()) == 3
        assert len(users.find({})) == 3

    def test_find_dict_simple(self, users):
        results = users.find({'role': 'admin'})
        assert len(results) == 1
        assert results[0]['name'] == 'Alice'

    def test_find_dict_multi_key(self, users):
        results = users.find({'role': 'user', 'age': 30})
        assert len(results) == 1
        assert results[0]['name'] == 'Bob'

    def test_find_one(self, users):
        doc = users.find_one({'name': 'Alice'})
        assert doc is not None
        assert doc['age'] == 25

    def test_find_one_absent(self, users):
        assert users.find_one({'name': 'ZZZ'}) is None

    def test_get_by_id(self, users):
        doc = users.get(1)
        assert doc is not None
        assert doc['name'] == 'Alice'

    def test_get_absent(self, users):
        assert users.get(999) is None


class TestUpdate:
    def test_update_dict(self, users):
        users.update({'name': 'Alice'}, {'age': 26})
        doc = users.find_one({'name': 'Alice'})
        assert doc['age'] == 26

    def test_update_by_id(self, users):
        users.update_by_id(1, {'age': 26})
        assert users.get(1)['age'] == 26

    def test_update_many(self, users):
        count = users.update_many({'role': 'user'}, {'role': 'member'})
        assert count == 2
        assert len(users.find({'role': 'member'})) == 2

    def test_upsert_existing(self, users):
        doc = users.upsert({'name': 'Alice'}, {'name': 'Alice', 'age': 99})
        assert doc['age'] == 99

    def test_upsert_absent(self, users):
        doc = users.upsert({'name': 'NewUser'}, {'name': 'NewUser', 'age': 18})
        assert doc['name'] == 'NewUser'
        assert users.count() == 4


class TestDelete:
    def test_delete_dict(self, users):
        users.delete({'name': 'Alice'})
        assert users.find_one({'name': 'Alice'}) is None
        assert users.count() == 2

    def test_delete_by_id(self, users):
        assert users.delete_by_id(1)
        assert users.get(1) is None

    def test_delete_many(self, users):
        count = users.delete_many({'role': 'user'})
        assert count == 2
        assert users.count() == 1

    def test_clear(self, users):
        users.clear()
        assert users.count() == 0

    def test_drop(self, db):
        db['users'].insert({'name': 'A'})
        db.drop('users')
        assert 'users' not in db.collections()
