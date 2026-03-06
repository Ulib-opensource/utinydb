"""Tests for SQL SELECT queries."""

import pytest
from utinydb import UTinyDB, SQLError


@pytest.fixture
def db():
    d = UTinyDB()
    u = d['users']
    u.insert({'name': 'Alice', 'age': 25, 'role': 'admin', 'email': 'a@mail.com'})
    u.insert({'name': 'Bob', 'age': 30, 'role': 'user', 'email': None})
    u.insert({'name': 'Charlie', 'age': 22, 'role': 'user', 'email': 'c@mail.com'})
    u.insert({'name': 'Diana', 'age': 28, 'role': 'admin', 'email': 'd@mail.com'})
    return d


class TestBasicSelect:
    def test_select_all(self, db):
        r = db.sql("SELECT * FROM users")
        assert len(r) == 4

    def test_select_columns(self, db):
        r = db.sql("SELECT name, age FROM users")
        assert len(r) == 4
        assert 'name' in r[0]
        assert 'age' in r[0]

    def test_select_alias(self, db):
        r = db.sql("SELECT name AS n FROM users")
        assert 'n' in r[0]

    def test_where_eq(self, db):
        r = db.sql("SELECT * FROM users WHERE name = 'Alice'")
        assert len(r) == 1
        assert r[0]['name'] == 'Alice'

    def test_where_gt(self, db):
        r = db.sql("SELECT * FROM users WHERE age > 25")
        assert len(r) == 2

    def test_where_like_percent(self, db):
        r = db.sql("SELECT * FROM users WHERE name LIKE 'A%'")
        assert len(r) == 1

    def test_where_like_underscore(self, db):
        r = db.sql("SELECT * FROM users WHERE name LIKE 'Bo_'")
        assert len(r) == 1

    def test_where_in(self, db):
        r = db.sql("SELECT * FROM users WHERE role IN ('admin', 'mod')")
        assert len(r) == 2

    def test_where_not_in(self, db):
        r = db.sql("SELECT * FROM users WHERE role NOT IN ('admin')")
        assert len(r) == 2

    def test_where_between(self, db):
        r = db.sql("SELECT * FROM users WHERE age BETWEEN 23 AND 29")
        assert len(r) == 2

    def test_where_is_null(self, db):
        r = db.sql("SELECT * FROM users WHERE email IS NULL")
        assert len(r) == 1
        assert r[0]['name'] == 'Bob'

    def test_where_is_not_null(self, db):
        r = db.sql("SELECT * FROM users WHERE email IS NOT NULL")
        assert len(r) == 3

    def test_where_and_or(self, db):
        r = db.sql("SELECT * FROM users WHERE age > 24 AND (role = 'admin' OR role = 'mod')")
        assert len(r) == 2

    def test_where_not(self, db):
        r = db.sql("SELECT * FROM users WHERE NOT role = 'admin'")
        assert len(r) == 2


class TestOrderByLimitOffset:
    def test_order_asc(self, db):
        r = db.sql("SELECT * FROM users ORDER BY name ASC")
        names = [row['name'] for row in r]
        assert names == sorted(names)

    def test_order_desc(self, db):
        r = db.sql("SELECT * FROM users ORDER BY age DESC")
        ages = [row['age'] for row in r]
        assert ages == sorted(ages, reverse=True)

    def test_limit(self, db):
        r = db.sql("SELECT * FROM users LIMIT 2")
        assert len(r) == 2

    def test_limit_offset(self, db):
        r = db.sql("SELECT * FROM users ORDER BY name ASC LIMIT 2 OFFSET 1")
        assert len(r) == 2
        assert r[0]['name'] == 'Bob'


class TestDistinct:
    def test_distinct(self, db):
        r = db.sql("SELECT DISTINCT role FROM users")
        roles = [row['role'] for row in r]
        assert len(roles) == 2


class TestAggregates:
    def test_count_star(self, db):
        r = db.sql("SELECT COUNT(*) AS total FROM users")
        assert r[0]['total'] == 4

    def test_avg(self, db):
        r = db.sql("SELECT AVG(age) AS avg_age FROM users")
        assert r[0]['avg_age'] == pytest.approx(26.25)

    def test_sum_min_max(self, db):
        r = db.sql("SELECT SUM(age) AS s, MIN(age) AS mi, MAX(age) AS ma FROM users")
        assert r[0]['s'] == 105
        assert r[0]['mi'] == 22
        assert r[0]['ma'] == 30


class TestGroupBy:
    def test_group_by(self, db):
        r = db.sql("SELECT role, COUNT(*) AS c FROM users GROUP BY role")
        assert len(r) == 2
        admin = next(row for row in r if row['role'] == 'admin')
        assert admin['c'] == 2

    def test_having(self, db):
        r = db.sql("SELECT role, COUNT(*) AS c FROM users GROUP BY role HAVING COUNT(*) > 1")
        assert len(r) == 2  # both have 2


class TestParams:
    def test_positional(self, db):
        r = db.sql("SELECT * FROM users WHERE age > ? AND role = ?", 25, 'admin')
        assert len(r) == 1
        assert r[0]['name'] == 'Diana'

    def test_named(self, db):
        r = db.sql("SELECT * FROM users WHERE age > :min_age AND role = :role",
                    min_age=25, role='admin')
        assert len(r) == 1

    def test_sql_one(self, db):
        r = db.sql_one("SELECT COUNT(*) AS total FROM users")
        assert r['total'] == 4


class TestSQLErrors:
    def test_syntax_error(self, db):
        with pytest.raises(SQLError):
            db.sql("SELET * FROM users")

    def test_unknown_table(self, db):
        with pytest.raises(SQLError):
            db.sql("SELECT * FROM fake")

    def test_missing_param(self, db):
        with pytest.raises(SQLError):
            db.sql("SELECT * FROM users WHERE age > ?")
