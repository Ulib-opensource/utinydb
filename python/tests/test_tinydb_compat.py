"""TinyDB API compatibility tests (TDL #1, #2, #3, #25)."""

import pytest
from utinydb import UTinyDB, Query


@pytest.fixture
def db():
    return UTinyDB()


class TestQueryCompat:
    def test_import_query(self):
        from utinydb import Query as Q
        assert Q is Query

    def test_query_attribute_style(self, db):
        User = Query()
        db['users'].insert({'name': 'Alice', 'age': 30})
        db['users'].insert({'name': 'Bob', 'age': 20})
        results = db['users'].search(User.name == 'Alice')
        assert len(results) == 1
        assert results[0]['name'] == 'Alice'

    def test_query_item_style_nested(self, db):
        User = Query()
        db['users'].insert({'name': 'Alice', 'address': {'city': 'Paris'}})
        r = db['users'].search(User['address']['city'] == 'Paris')
        assert len(r) == 1
        r = db['users'].search(User.address.city == 'Paris')
        assert len(r) == 1

    def test_query_combinators(self, db):
        User = Query()
        db['users'].insert({'name': 'Alice', 'age': 30})
        db['users'].insert({'name': 'Bob', 'age': 20})
        r = db['users'].search((User.age >= 18) & (User.name == 'Bob'))
        assert len(r) == 1
        r = db['users'].search((User.age < 25) | (User.name == 'Alice'))
        assert len(r) == 2


class TestTableAPI:
    def test_table_alias(self, db):
        users = db.table('users')
        assert users is db['users']

    def test_tables_alias(self, db):
        db.table('users').insert({'a': 1})
        assert 'users' in db.tables()
        assert db.tables() == db.collections()

    def test_db_insert_all_search(self, db):
        db.insert({'name': 'Alice'})
        db.insert({'name': 'Bob'})
        User = Query()
        assert len(db.all()) == 2
        assert len(db.search(User.name == 'Alice')) == 1

    def test_db_get_by_doc_id(self, db):
        doc = db.insert({'name': 'Alice'})
        assert db.get(doc['_id'])['name'] == 'Alice'

    def test_db_remove(self, db):
        db.insert({'name': 'Alice'})
        db.insert({'name': 'Bob'})
        User = Query()
        removed = db.remove(User.name == 'Alice')
        assert removed == 1
        assert len(db.all()) == 1

    def test_db_truncate(self, db):
        db.insert({'a': 1})
        db.truncate()
        assert db.all() == []

    def test_db_count(self, db):
        db.insert({'age': 30})
        db.insert({'age': 10})
        User = Query()
        assert db.count() == 2
        assert db.count(User.age > 20) == 1


class TestDocIdCompat:
    """doc_id (TinyDB) == _id (UTinyDB): one single documented mapping."""

    def test_get_by_doc_id(self, db):
        doc = db['users'].insert({'name': 'Alice'})
        assert db['users'].get(doc['_id'])['name'] == 'Alice'

    def test_update_by_doc_id(self, db):
        doc = db['users'].insert({'name': 'Alice'})
        assert db['users'].update_by_id(doc['_id'], {'name': 'Zoe'}) is True
        assert db['users'].get(doc['_id'])['name'] == 'Zoe'

    def test_delete_by_doc_id(self, db):
        doc = db['users'].insert({'name': 'Alice'})
        assert db['users'].delete_by_id(doc['_id']) is True
        assert db['users'].get(doc['_id']) is None

    def test_user_supplied_id_is_ignored(self, db):
        doc = db['users'].insert({'_id': 42, 'name': 'Alice'})
        assert doc['_id'] != 42
        assert db['users'].get(42) is None

    def test_collection_aliases(self, db):
        users = db['users']
        users.insert({'name': 'A'})
        users.insert({'name': 'B'})
        assert len(users.all()) == 2
        User = Query()
        assert len(users.search(User.name == 'A')) == 1
        users.remove(User.name == 'A')
        assert users.count() == 1
        users.truncate()
        assert users.count() == 0
