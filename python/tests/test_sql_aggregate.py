"""Tests for SQL aggregation functions."""

import pytest
from utinydb import UTinyDB


@pytest.fixture
def db():
    d = UTinyDB()
    u = d['users']
    u.insert({'name': 'Alice', 'age': 25, 'role': 'admin', 'score': 90})
    u.insert({'name': 'Bob', 'age': 30, 'role': 'user', 'score': 80})
    u.insert({'name': 'Charlie', 'age': 22, 'role': 'user', 'score': 95})
    u.insert({'name': 'Diana', 'age': 28, 'role': 'admin', 'score': 85})
    return d


class TestAggregates:
    def test_count(self, db):
        r = db.sql_one("SELECT COUNT(*) AS total FROM users")
        assert r['total'] == 4

    def test_avg(self, db):
        r = db.sql_one("SELECT AVG(age) AS avg_age FROM users WHERE role = 'admin'")
        assert r['avg_age'] == pytest.approx(26.5)

    def test_sum(self, db):
        r = db.sql_one("SELECT SUM(score) AS total FROM users")
        assert r['total'] == 350

    def test_min_max(self, db):
        r = db.sql_one("SELECT MIN(age) AS youngest, MAX(age) AS oldest FROM users")
        assert r['youngest'] == 22
        assert r['oldest'] == 30


class TestGroupBy:
    def test_group_count(self, db):
        r = db.sql("SELECT role, COUNT(*) AS c FROM users GROUP BY role")
        assert len(r) == 2

    def test_group_avg(self, db):
        r = db.sql("SELECT role, AVG(score) AS avg_score FROM users GROUP BY role")
        admin = next(row for row in r if row['role'] == 'admin')
        assert admin['avg_score'] == pytest.approx(87.5)

    def test_having(self, db):
        r = db.sql("SELECT role, AVG(score) AS a FROM users GROUP BY role HAVING AVG(score) > 86")
        assert len(r) == 2  # admin 87.5, user 87.5

    def test_group_by_order(self, db):
        r = db.sql("SELECT role, COUNT(*) AS c FROM users GROUP BY role ORDER BY c DESC")
        assert len(r) == 2
