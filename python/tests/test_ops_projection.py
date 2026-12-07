"""Atomic operations, nested documents, projections (TDL #19, #20, #21)."""

import pytest

from utinydb import UTinyDB, ops, QueryError


@pytest.fixture
def db():
    return UTinyDB()


@pytest.fixture
def users(db):
    u = db['users']
    u.insert({'name': 'Alice', 'age': 25, 'counters': {'views': 10},
              'tags': ['a'], 'on': False})
    return u


class TestExtendedOps:
    def test_set(self, users):
        users.update({'name': 'Alice'}, ops.set('role', 'admin'))
        assert users.find()[0]['role'] == 'admin'

    def test_set_creates_nested_path(self, users):
        users.update({'name': 'Alice'}, ops.set('address.city', 'Paris'))
        assert users.find()[0]['address'] == {'city': 'Paris'}

    def test_unset(self, users):
        users.update({'name': 'Alice'}, ops.unset('age'))
        assert 'age' not in users.find()[0]

    def test_unset_nested(self, users):
        users.update({'name': 'Alice'}, ops.unset('counters.views'))
        assert users.find()[0]['counters'] == {}

    def test_min(self, users):
        users.update({'name': 'Alice'}, ops.min('age', 18))
        assert users.find()[0]['age'] == 18  # 18 < 25 → applied
        users.update({'name': 'Alice'}, ops.min('age', 99))
        assert users.find()[0]['age'] == 18  # 99 > 18 → ignored

    def test_max(self, users):
        users.update({'name': 'Alice'}, ops.max('age', 99))
        assert users.find()[0]['age'] == 99
        users.update({'name': 'Alice'}, ops.max('age', 5))
        assert users.find()[0]['age'] == 99

    def test_add_to_set(self, users):
        users.update({'name': 'Alice'}, [ops.add_to_set('tags', 'b'),
                                         ops.add_to_set('tags', 'b')])
        assert users.find()[0]['tags'] == ['a', 'b']

    def test_add_to_set_creates_list(self, users):
        users.update({'name': 'Alice'}, ops.add_to_set('new_list', 'x'))
        assert users.find()[0]['new_list'] == ['x']

    def test_toggle(self, users):
        users.update({'name': 'Alice'}, ops.toggle('on'))
        assert users.find()[0]['on'] is True
        users.update({'name': 'Alice'}, ops.toggle('on'))
        assert users.find()[0]['on'] is False

    def test_toggle_missing_field_becomes_true(self, users):
        users.update({'name': 'Alice'}, ops.toggle('missing'))
        assert users.find()[0]['missing'] is True

    def test_current_timestamp(self, users):
        from datetime import datetime
        users.update({'name': 'Alice'}, ops.current_timestamp('seen'))
        assert isinstance(users.find()[0]['seen'], datetime)

    def test_increment_on_missing_field(self, users):
        users.update({'name': 'Alice'}, ops.increment('brand_new', 5))
        assert users.find()[0]['brand_new'] == 5

    def test_nested_increment(self, users):
        users.update({'name': 'Alice'}, ops.increment('counters.views', 5))
        assert users.find()[0]['counters']['views'] == 15

    def test_rename(self, users):
        users.update({'name': 'Alice'}, ops.rename_field('name', 'fullname'))
        assert users.find()[0]['fullname'] == 'Alice'
        assert 'name' not in users.find()[0]

    def test_push_pull_still_work(self, users):
        users.update({'name': 'Alice'}, ops.push('tags', 'z'))
        assert 'z' in users.find()[0]['tags']
        users.update({'name': 'Alice'}, ops.pull('tags', 'z'))
        assert 'z' not in users.find()[0]['tags']

    def test_ops_persist(self, users):
        users.update({'name': 'Alice'}, ops.set('saved', True))
        assert users._db['users'].find()[0]['saved'] is True


class TestNestedDocuments:
    def test_read_nested_via_query(self, users):
        from utinydb import where
        r = users.find(where('counters.views') > 5)
        assert len(r) == 1

    def test_update_nested_keeps_siblings(self, users):
        users.update({'name': 'Alice'}, {'counters.views': 99})
        doc = users.find()[0]
        assert doc['counters']['views'] == 99

    def test_auto_creates_intermediate_dicts(self, users):
        users.update({'name': 'Alice'}, {'a.b.c': 1})
        assert users.find()[0]['a'] == {'b': {'c': 1}}

    def test_index_on_nested_field(self, users):
        users.insert({'name': 'Bob', 'counters': {'views': 10}})
        users.create_index('counters.views')
        r = users.find({'counters.views': 10})
        assert len(r) == 2

    def test_sort_by_nested(self, users):
        users.insert({'name': 'Bob', 'counters': {'views': 5}})
        r = users.find(order_by='-counters.views')
        assert r[0]['name'] == 'Alice'

    def test_group_by_nested(self, users):
        users.insert({'name': 'Bob', 'counters': {'views': 10}})
        rows = users.group_by('counters.views', count=True)
        assert rows[0]['count'] == 2


class TestProjection:
    def test_fields_dot_notation(self, users):
        users.insert({'name': 'Bob', 'address': {'city': 'Paris', 'zip': 'x'}})
        r = users.find(fields=['name', 'address.city'])
        row = [x for x in r if x['name'] == 'Bob'][0]
        assert row['address'] == {'city': 'Paris'}
        assert '_id' in row

    def test_exclude_dot_notation(self, users):
        users.insert({'name': 'Bob', 'address': {'city': 'Paris', 'zip': 'x'}})
        r = users.find(exclude=['address.zip'])
        row = [x for x in r if x['name'] == 'Bob'][0]
        assert row['address'] == {'city': 'Paris'}

    def test_projection_returns_copies(self, users):
        r = users.find(fields=['name'])
        r[0]['name'] = 'MUTATED'
        assert users.find()[0]['name'] == 'Alice'


class TestIdImmutableInProjection:
    def test_projected_id_not_writable_back(self, users):
        r = users.find(fields=['name'])
        r[0]['_id'] = 999  # just a copy — cannot affect the store
        assert users.find()[0]['_id'] == 1
