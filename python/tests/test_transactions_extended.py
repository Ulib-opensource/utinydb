"""Transactions: nesting, write-failure rollback, thread documentation (TDL #15)."""

import os
import tempfile

import pytest

from utinydb import UTinyDB, TransactionError, StorageError


@pytest.fixture
def db():
    d = UTinyDB()
    d['users'].insert({'name': 'Alice', 'age': 25})
    return d


class TestNestedTransactions:
    def test_nested_shares_outer_commit(self, db):
        with db.transaction() as outer:
            with db.transaction() as inner:
                inner['users'].insert({'name': 'Inner'})
                assert inner.nested is True
            # inner did not commit yet — still only in outer snapshot
        assert db['users'].count() == 2

    def test_nested_rollback_discards_everything(self, db):
        try:
            with db.transaction() as outer:
                outer['users'].insert({'name': 'Outer'})
                with db.transaction() as inner:
                    inner['users'].insert({'name': 'Inner'})
                    raise RuntimeError("boom")
        except RuntimeError:
            pass
        assert db['users'].count() == 1  # only Alice survives

    def test_nested_handle_writes_to_outer_snapshot(self, db):
        with db.transaction():
            with db.transaction() as inner:
                inner['users'].insert({'name': 'Via nested handle'})
        names = [d['name'] for d in db['users'].all()]
        assert 'Via nested handle' in names


class TestWriteFailure:
    def test_commit_failure_restores_state(self, db, monkeypatch):
        with pytest.raises(TransactionError, match='rolled back'):
            with db.transaction() as tx:
                tx['users'].insert({'name': 'Charlie'})
                # break the save
                monkeypatch.setattr(tx._db._storage, 'save',
                                    lambda *a, **k: (_ for _ in ()).throw(
                                        OSError("disk full")))
        # state restored to pre-transaction
        assert [d['name'] for d in db['users'].all()] == ['Alice']
        assert db._tx_depth == 0

    def test_double_commit_rejected(self, db):
        tx = db.begin()
        tx['users'].insert({'name': 'X'})
        tx.commit()
        with pytest.raises(TransactionError, match='already finished'):
            tx.commit()

    def test_commit_after_rollback_rejected(self, db):
        tx = db.begin()
        tx['users'].insert({'name': 'X'})
        tx.rollback()
        with pytest.raises(TransactionError, match='already finished'):
            tx.commit()


class TestTransactionPersistence:
    def test_commit_is_saved(self):
        path = tempfile.mktemp(suffix='.json')
        try:
            db = UTinyDB(path)
            db['users'].insert({'name': 'Alice'})
            with db.transaction() as tx:
                tx['users'].insert({'name': 'Committed'})
            db.close()

            db2 = UTinyDB(path)
            names = [d['name'] for d in db2['users'].all()]
            assert 'Committed' in names
            db2.close()
        finally:
            if os.path.exists(path):
                os.unlink(path)

    def test_rollback_keeps_file_unchanged(self):
        path = tempfile.mktemp(suffix='.json')
        try:
            db = UTinyDB(path)
            db['users'].insert({'name': 'Alice'})
            try:
                with db.transaction() as tx:
                    tx['users'].insert({'name': 'Ghost'})
                    raise ValueError("nope")
            except ValueError:
                pass
            db.close()

            db2 = UTinyDB(path)
            names = [d['name'] for d in db2['users'].all()]
            assert 'Ghost' not in names
            db2.close()
        finally:
            if os.path.exists(path):
                os.unlink(path)


class TestTransactionIsolationDocs:
    def test_operations_serialized_by_lock(self, db):
        """Concurrent thread ops are serialized (documented behavior)."""
        import threading
        errors = []

        def worker(n):
            try:
                for i in range(20):
                    db['users'].insert({'name': f'w{n}-{i}'})
            except Exception as e:  # pragma: no cover
                errors.append(e)

        threads = [threading.Thread(target=worker, args=(i,)) for i in range(4)]
        for t in threads:
            t.start()
        for t in threads:
            t.join()
        assert errors == []
        assert db['users'].count() == 1 + 80
