"""Tests for transactions."""

import pytest
from utinydb import UTinyDB


@pytest.fixture
def db():
    d = UTinyDB()
    d['users'].insert({'name': 'Alice', 'age': 25})
    d['users'].insert({'name': 'Bob', 'age': 30})
    return d


class TestTransaction:
    def test_commit(self, db):
        with db.transaction() as tx:
            tx['users'].insert({'name': 'Charlie', 'age': 22})
        assert db['users'].count() == 3

    def test_rollback_on_exception(self, db):
        try:
            with db.transaction() as tx:
                tx['users'].insert({'name': 'Charlie', 'age': 22})
                raise ValueError("Oops")
        except ValueError:
            pass
        # Rollback: Charlie should NOT be in the DB
        assert db['users'].count() == 2

    def test_manual_commit(self, db):
        tx = db.begin()
        tx['users'].insert({'name': 'Charlie', 'age': 22})
        tx.commit()
        assert db['users'].count() == 3

    def test_manual_rollback(self, db):
        tx = db.begin()
        tx['users'].insert({'name': 'Charlie', 'age': 22})
        tx.rollback()
        assert db['users'].count() == 2

    def test_multi_collection_rollback(self, db):
        db['posts'].insert({'title': 'Hello', 'author_id': 1})
        initial_users = db['users'].count()
        initial_posts = db['posts'].count()

        try:
            with db.transaction() as tx:
                tx['users'].insert({'name': 'Charlie', 'age': 22})
                tx['posts'].insert({'title': 'New Post', 'author_id': 3})
                raise RuntimeError("Rollback!")
        except RuntimeError:
            pass

        assert db['users'].count() == initial_users
        assert db['posts'].count() == initial_posts
