"""Transaction support with snapshot/rollback."""

from __future__ import annotations

import copy
from typing import Any, TYPE_CHECKING

if TYPE_CHECKING:
    from .database import UTinyDB


class TransactionCollection:
    """Proxy collection that operates on snapshot data."""

    def __init__(self, name: str, tx: Transaction):
        self._name = name
        self._tx = tx
        # Get or create the collection proxy
        from .collection import Collection
        if name not in tx._snapshot:
            tx._snapshot[name] = []
        self._col = Collection(name, tx._snapshot[name], tx._dummy_db)

    def __getattr__(self, name: str) -> Any:
        return getattr(self._col, name)


class _DummyDB:
    """Minimal DB interface for collections inside a transaction (no auto-save)."""

    def _auto_save(self) -> None:
        pass


class Transaction:
    """Transaction with commit/rollback support."""

    def __init__(self, db: UTinyDB):
        self._db = db
        self._snapshot = copy.deepcopy(db._data)
        self._committed = False
        self._dummy_db = _DummyDB()

    def __getitem__(self, name: str) -> TransactionCollection:
        return TransactionCollection(name, self)

    def commit(self) -> None:
        self._db._data = self._snapshot
        # Invalidate cached collections so they pick up the new data lists
        self._db._collections.clear()
        self._db._save()
        self._committed = True

    def rollback(self) -> None:
        self._snapshot = None
        self._committed = False

    def __enter__(self) -> Transaction:
        return self

    def __exit__(self, exc_type: Any, exc_val: Any, exc_tb: Any) -> None:
        if exc_type is None and not self._committed:
            self.commit()
        elif exc_type is not None and not self._committed:
            self.rollback()
