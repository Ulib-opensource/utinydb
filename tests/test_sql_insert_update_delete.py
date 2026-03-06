"""Tests for SQL INSERT, UPDATE, DELETE."""

import pytest
from utinydb import UTinyDB


@pytest.fixture
def db():
    d = UTinyDB()
    u = d['users']
    u.insert({'name': 'Alice', 'age': 25, 'role': 'admin'})
    u.insert({'name': 'Bob', 'age': 30, 'role': 'user'})
    return d


class TestSQLInsert:
    def test_insert(self, db):
        db.sql("INSERT INTO users (name, age, role) VALUES ('Charlie', 22, 'user')")
        assert db['users'].count() == 3

    def test_insert_params(self, db):
        db.sql("INSERT INTO users (name, age) VALUES (?, ?)", 'Diana', 28)
        assert db['users'].count() == 3
        assert db['users'].find_one({'name': 'Diana'}) is not None


class TestSQLUpdate:
    def test_update(self, db):
        affected = db.sql_exec("UPDATE users SET role = 'veteran' WHERE age > 25")
        assert affected == 1
        bob = db['users'].find_one({'name': 'Bob'})
        assert bob['role'] == 'veteran'

    def test_update_expr(self, db):
        affected = db.sql_exec("UPDATE users SET age = age + 1 WHERE name = 'Alice'")
        assert affected == 1
        alice = db['users'].find_one({'name': 'Alice'})
        assert alice['age'] == 26

    def test_update_multi(self, db):
        affected = db.sql_exec("UPDATE users SET role = 'member' WHERE role = 'user'")
        assert affected == 1


class TestSQLDelete:
    def test_delete(self, db):
        affected = db.sql_exec("DELETE FROM users WHERE name = 'Alice'")
        assert affected == 1
        assert db['users'].count() == 1

    def test_delete_multi(self, db):
        db['users'].insert({'name': 'Charlie', 'age': 22, 'role': 'user'})
        affected = db.sql_exec("DELETE FROM users WHERE role = 'user'")
        assert affected == 2
        assert db['users'].count() == 1
