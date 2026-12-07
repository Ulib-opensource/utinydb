"""Tests for edge cases and aggregation API."""

import pytest
from utinydb import UTinyDB, where, ops, UTinyDBError


@pytest.fixture
def db():
    d = UTinyDB()
    u = d['users']
    u.insert({'name': 'Alice', 'age': 25, 'role': 'admin', 'score': 90, 'tags': ['vip']})
    u.insert({'name': 'Bob', 'age': 30, 'role': 'user', 'score': 80, 'tags': ['new']})
    u.insert({'name': 'Charlie', 'age': 22, 'role': 'user', 'score': 95, 'tags': ['vip', 'new']})
    return d


class TestAggregationAPI:
    def test_count(self, db):
        assert db['users'].count() == 3

    def test_count_filter(self, db):
        assert db['users'].count({'role': 'admin'}) == 1
        assert db['users'].count(where('age') > 24) == 2

    def test_exists(self, db):
        assert db['users'].exists({'name': 'Alice'})
        assert not db['users'].exists({'name': 'ZZZ'})

    def test_min_max(self, db):
        assert db['users'].min('age') == 22
        assert db['users'].max('age') == 30

    def test_avg(self, db):
        avg = db['users'].avg('age')
        assert avg == pytest.approx(25.666, rel=0.01)

    def test_sum(self, db):
        assert db['users'].sum('score') == 265

    def test_avg_with_filter(self, db):
        avg = db['users'].avg('age', {'role': 'user'})
        assert avg == pytest.approx(26.0)

    def test_distinct(self, db):
        roles = db['users'].distinct('role')
        assert set(roles) == {'admin', 'user'}

    def test_group_by(self, db):
        groups = db['users'].group_by('role', count=True)
        assert len(groups) == 2
        admin = next(g for g in groups if g['role'] == 'admin')
        assert admin['count'] == 1


class TestAtomicOps:
    def test_increment(self, db):
        db['users'].update({'name': 'Alice'}, ops.increment('age', 1))
        assert db['users'].find_one({'name': 'Alice'})['age'] == 26

    def test_decrement(self, db):
        db['users'].update({'name': 'Alice'}, ops.decrement('score', 10))
        assert db['users'].find_one({'name': 'Alice'})['score'] == 80

    def test_push(self, db):
        db['users'].update({'name': 'Alice'}, ops.push('tags', 'verified'))
        doc = db['users'].find_one({'name': 'Alice'})
        assert 'verified' in doc['tags']

    def test_pull(self, db):
        db['users'].update({'name': 'Alice'}, ops.pull('tags', 'vip'))
        doc = db['users'].find_one({'name': 'Alice'})
        assert 'vip' not in doc['tags']

    def test_remove_field(self, db):
        db['users'].update({'name': 'Alice'}, ops.remove_field('score'))
        doc = db['users'].find_one({'name': 'Alice'})
        assert 'score' not in doc

    def test_rename_field(self, db):
        db['users'].update({'name': 'Alice'}, ops.rename_field('score', 'points'))
        doc = db['users'].find_one({'name': 'Alice'})
        assert 'score' not in doc
        assert doc['points'] == 90

    def test_combined_ops(self, db):
        db['users'].update({'name': 'Alice'}, [
            ops.increment('age', 1),
            ops.push('tags', 'veteran'),
            ops.remove_field('score'),
        ])
        doc = db['users'].find_one({'name': 'Alice'})
        assert doc['age'] == 26
        assert 'veteran' in doc['tags']
        assert 'score' not in doc


class TestEdgeCases:
    def test_empty_collection(self, db):
        empty = db['empty']
        assert empty.count() == 0
        assert empty.find() == []
        assert empty.find_one({}) is None

    def test_collections_list(self, db):
        assert 'users' in db.collections()

    def test_context_manager(self):
        with UTinyDB() as db:
            db['test'].insert({'x': 1})
            assert db['test'].count() == 1
