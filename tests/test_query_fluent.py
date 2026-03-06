"""Tests for fluent query syntax (where)."""

import pytest
from utinydb import UTinyDB, where


@pytest.fixture
def users():
    db = UTinyDB()
    u = db['users']
    u.insert({'name': 'Alice', 'age': 25, 'role': 'admin', 'tags': ['vip', 'premium'], 'email': 'a@mail.com'})
    u.insert({'name': 'Bob', 'age': 30, 'role': 'user', 'tags': ['new'], 'email': None})
    u.insert({'name': 'Charlie', 'age': 22, 'role': 'user', 'tags': ['vip']})
    u.insert({'name': 'Diana', 'age': 28, 'role': 'admin', 'address': {'city': 'Paris', 'zip': '75001'}})
    return u


class TestComparison:
    def test_eq(self, users):
        assert len(users.find(where('name') == 'Alice')) == 1

    def test_ne(self, users):
        assert len(users.find(where('name') != 'Alice')) == 3

    def test_gt(self, users):
        assert len(users.find(where('age') > 25)) == 2

    def test_ge(self, users):
        assert len(users.find(where('age') >= 25)) == 3

    def test_lt(self, users):
        assert len(users.find(where('age') < 25)) == 1

    def test_le(self, users):
        assert len(users.find(where('age') <= 25)) == 2


class TestString:
    def test_contains(self, users):
        assert len(users.find(where('name').contains('lic'))) == 1

    def test_startswith(self, users):
        assert len(users.find(where('name').startswith('A'))) == 1

    def test_endswith(self, users):
        assert len(users.find(where('name').endswith('ce'))) == 1

    def test_matches(self, users):
        assert len(users.find(where('name').matches(r'^[A-C]'))) == 3


class TestList:
    def test_is_in(self, users):
        assert len(users.find(where('role').is_in(['admin', 'mod']))) == 2

    def test_not_in(self, users):
        assert len(users.find(where('role').not_in(['admin']))) == 2

    def test_has_item(self, users):
        assert len(users.find(where('tags').has_item('vip'))) == 2

    def test_has_all(self, users):
        assert len(users.find(where('tags').has_all(['vip', 'premium']))) == 1

    def test_has_any(self, users):
        assert len(users.find(where('tags').has_any(['vip', 'new']))) == 3


class TestNull:
    def test_is_null(self, users):
        # Bob (None) + Charlie (missing) + Diana (missing)
        assert len(users.find(where('email').is_null())) == 3

    def test_is_not_null(self, users):
        # Only Alice has a non-null email
        assert len(users.find(where('email').is_not_null())) == 1


class TestOther:
    def test_between(self, users):
        assert len(users.find(where('age').between(23, 29))) == 2

    def test_exists(self, users):
        assert len(users.find(where('address').exists())) == 1

    def test_not_exists(self, users):
        assert len(users.find(where('address').not_exists())) == 3

    def test_test_callback(self, users):
        assert len(users.find(where('age').test(lambda x: x % 2 == 0))) == 3  # 30, 22, 28

    def test_dot_notation(self, users):
        assert len(users.find(where('address.city') == 'Paris')) == 1


class TestLogical:
    def test_and(self, users):
        q = (where('age') > 18) & (where('role') == 'admin')
        assert len(users.find(q)) == 2

    def test_or(self, users):
        q = (where('age') < 23) | (where('role') == 'admin')
        assert len(users.find(q)) == 3

    def test_not(self, users):
        q = ~(where('role') == 'admin')
        assert len(users.find(q)) == 2


class TestUpdateDelete:
    def test_update_fluent(self, users):
        users.update(where('age') > 29, {'role': 'senior'})
        assert users.find_one({'name': 'Bob'})['role'] == 'senior'

    def test_delete_fluent(self, users):
        users.delete(where('age') < 23)
        assert users.count() == 3
