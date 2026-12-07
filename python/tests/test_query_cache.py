"""Query result cache (TDL #6)."""

import pytest
from utinydb import UTinyDB, Query


@pytest.fixture
def db():
    d = UTinyDB(query_cache=True, cache_size=4)
    c = d['users']
    c.insert({'name': 'Alice', 'age': 30})
    c.insert({'name': 'Bob', 'age': 20})
    return d


class TestQueryCache:
    def test_cache_hit(self, db):
        c = db['users']
        before = db.query_cache.hits
        r1 = c.find({'age': 30})
        r2 = c.find({'age': 30})
        assert r1 == r2
        assert db.query_cache.hits == before + 1

    def test_results_are_copies(self, db):
        c = db['users']
        r1 = c.find({'age': 30})
        r1[0]['name'] = 'MUTATED'
        r2 = c.find({'age': 30})
        assert r2[0]['name'] == 'Alice'

    def test_invalidation_on_insert(self, db):
        c = db['users']
        assert len(c.find({'age': 30})) == 1
        c.insert({'name': 'Eve', 'age': 30})
        assert len(c.find({'age': 30})) == 2

    def test_invalidation_on_update(self, db):
        c = db['users']
        assert len(c.find({'age': 30})) == 1
        c.update({'name': 'Alice'}, {'age': 20})
        assert len(c.find({'age': 30})) == 0

    def test_invalidation_on_delete(self, db):
        c = db['users']
        assert len(c.find({'age': 20})) == 1
        c.delete({'name': 'Bob'})
        assert len(c.find({'age': 20})) == 0

    def test_invalidation_on_clear(self, db):
        c = db['users']
        c.find({'age': 30})
        c.clear()
        assert c.find({'age': 30}) == []

    def test_invalidation_scoped_per_collection(self, db):
        db['posts'].insert({'title': 'x', 'age': 30})
        db['posts'].find({'age': 30})
        hits_before = db.query_cache.hits
        db['posts'].find({'age': 30})
        assert db.query_cache.hits == hits_before + 1
        db['users'].insert({'name': 'Z', 'age': 99})
        # posts cache untouched by users mutation
        db['posts'].find({'age': 30})
        assert db.query_cache.hits == hits_before + 2

    def test_disable(self, db):
        db.disable_query_cache()
        c = db['users']
        c.find({'age': 30})
        hits = db.query_cache.hits
        c.find({'age': 30})
        assert db.query_cache.hits == hits  # no new hits while disabled
        db.enable_query_cache()
        c.find({'age': 30})  # repopulates the cache (miss)
        c.find({'age': 30})  # now a hit again
        assert db.query_cache.hits == hits + 1

    def test_query_objects_not_cached(self, db):
        c = db['users']
        User = Query()
        c.search(User.age == 30)
        hits = db.query_cache.hits
        c.search(User.age == 30)
        assert db.query_cache.hits == hits

    def test_cache_size_bound(self):
        d = UTinyDB(query_cache=True, cache_size=2)
        c = d['c']
        for i in range(10):
            c.insert({'v': i})
        for i in range(10):
            c.find({'v': i})
        assert len(d.query_cache) <= 2

    def test_options_part_of_key(self, db):
        c = db['users']
        r1 = c.find({'age': 30}, limit=1)
        r2 = c.find({'age': 30}, limit=5)
        assert len(r1) == 1 and len(r2) == 1
        # different options → separate entries
        assert len(d_query_cache_keys(db)) >= 2


def d_query_cache_keys(db):
    return list(db.query_cache._store)


class TestSqlInvalidatesCache:
    def test_sql_update_invalidates(self, db):
        c = db['users']
        assert len(c.find({'age': 30})) == 1
        db.sql("UPDATE users SET age = 31 WHERE name = 'Alice'")
        assert len(c.find({'age': 30})) == 0

    def test_sql_delete_invalidates(self, db):
        c = db['users']
        c.find({'age': 20})
        db.sql("DELETE FROM users WHERE name = 'Bob'")
        assert len(c.find({'age': 20})) == 0

    def test_sql_insert_invalidates(self, db):
        c = db['users']
        c.find({'age': 30})
        db.sql("INSERT INTO users (name, age) VALUES ('Zoe', 30)")
        assert len(c.find({'age': 30})) == 2
