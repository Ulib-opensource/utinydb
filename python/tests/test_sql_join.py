"""Tests for SQL JOIN operations."""

import pytest
from utinydb import UTinyDB


@pytest.fixture
def db():
    d = UTinyDB()
    u = d['users']
    u.insert({'name': 'Alice', 'role': 'admin'})
    u.insert({'name': 'Bob', 'role': 'user'})
    u.insert({'name': 'Charlie', 'role': 'user'})

    p = d['posts']
    p.insert({'title': 'Hello', 'author_id': 1})
    p.insert({'title': 'World', 'author_id': 1})
    p.insert({'title': 'Python', 'author_id': 2})
    return d


class TestJoin:
    def test_inner_join(self, db):
        r = db.sql("""
            SELECT u.name, p.title
            FROM users u
            JOIN posts p ON p.author_id = u._id
        """)
        assert len(r) == 3
        alice_posts = [row for row in r if row['name'] == 'Alice']
        assert len(alice_posts) == 2

    def test_join_with_where(self, db):
        r = db.sql("""
            SELECT u.name, p.title
            FROM users u
            JOIN posts p ON p.author_id = u._id
            WHERE u.role = 'admin'
        """)
        assert len(r) == 2

    def test_left_join(self, db):
        r = db.sql("""
            SELECT u.name, p.title
            FROM users u
            LEFT JOIN posts p ON p.author_id = u._id
        """)
        # Alice(2) + Bob(1) + Charlie(1 with NULL)
        assert len(r) == 4
        charlie = [row for row in r if row['name'] == 'Charlie']
        assert len(charlie) == 1
        assert charlie[0]['title'] is None

    def test_left_join_count(self, db):
        r = db.sql("""
            SELECT u.name, COUNT(p._id) AS post_count
            FROM users u
            LEFT JOIN posts p ON p.author_id = u._id
            GROUP BY u.name
            ORDER BY post_count DESC
        """)
        assert len(r) == 3
        assert r[0]['name'] == 'Alice'
        assert r[0]['post_count'] == 2
