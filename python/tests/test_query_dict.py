"""Tests for sort, pagination, and projection."""

import pytest
from utinydb import UTinyDB, where


@pytest.fixture
def users():
    db = UTinyDB()
    u = db['users']
    u.insert({'name': 'Alice', 'age': 25, 'role': 'admin', 'secret': 's1'})
    u.insert({'name': 'Bob', 'age': 30, 'role': 'user', 'secret': 's2'})
    u.insert({'name': 'Charlie', 'age': 22, 'role': 'user', 'secret': 's3'})
    u.insert({'name': 'Diana', 'age': 28, 'role': 'admin', 'secret': 's4'})
    return u


class TestOrderBy:
    def test_asc(self, users):
        results = users.find({}, order_by='name')
        names = [r['name'] for r in results]
        assert names == ['Alice', 'Bob', 'Charlie', 'Diana']

    def test_desc(self, users):
        results = users.find({}, order_by='-age')
        ages = [r['age'] for r in results]
        assert ages == [30, 28, 25, 22]

    def test_multi(self, users):
        results = users.find({}, order_by=['role', '-age'])
        # admin first (sorted by role asc), then within each role by age desc
        assert results[0]['name'] == 'Diana' or results[0]['name'] == 'Alice'


class TestLimitOffset:
    def test_limit(self, users):
        assert len(users.find({}, limit=2)) == 2

    def test_offset(self, users):
        results = users.find({}, offset=2)
        assert len(results) == 2

    def test_limit_offset(self, users):
        results = users.find({}, limit=2, offset=1)
        assert len(results) == 2


class TestProjection:
    def test_fields(self, users):
        results = users.find({}, fields=['name'])
        for r in results:
            assert 'name' in r
            assert '_id' in r
            assert 'age' not in r

    def test_exclude(self, users):
        results = users.find({}, exclude=['secret'])
        for r in results:
            assert 'secret' not in r
            assert 'name' in r

    def test_combined(self, users):
        results = users.find(
            where('age') > 18,
            order_by='-age',
            limit=2,
            fields=['name', 'age'],
        )
        assert len(results) == 2
        assert results[0]['age'] == 30
        assert 'role' not in results[0]
