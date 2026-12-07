"""Transaction support with snapshot/rollback.

Semantics (documented):

* **Atomic commit** — the snapshot is swapped in and persisted with one
  atomic file write; a crash during commit leaves either the old or the
  new file, never a torn one.
* **Exception → rollback** — leaving the ``with`` block with an exception
  discards the snapshot.
* **Write failure → rollback** — if persisting the commit fails, the
  in-memory database is restored to its pre-transaction state and a
  ``TransactionError`` is raised.
* **Nesting** — nested ``with db.transaction():`` blocks join the outer
  transaction; only the outermost commit/rollback takes effect.
* **Threads** — operations are serialized by the database RLock and the
  snapshot is taken under that lock. Transactions are *not* isolated from
  concurrent writers: a later commit simply overwrites (last commit wins).
"""

from __future__ import annotations

import copy
from typing import Any, TYPE_CHECKING

from .errors import TransactionError

if TYPE_CHECKING:
    from .database import UTinyDB


class TransactionCollection:
    """Proxy collection that operates on snapshot data."""

    def __init__(self, name: str, tx: "Transaction"):
        self._name = name
        self._tx = tx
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
        self._committed = False
        self._rolled_back = False
        self._dummy_db = _DummyDB()
        if getattr(db, '_tx_depth', 0) > 0:
            # Nested transaction: join the outer one (no separate snapshot).
            outer = getattr(db, '_active_tx', None)
            if outer is None:
                raise TransactionError("inconsistent transaction state")
            self._nested = True
            self._outer = outer
            self._snapshot = None
            return
        self._nested = False
        self._outer = None
        with db._lock:
            self._snapshot = copy.deepcopy(db._data)
            db._tx_depth = 1
            db._active_tx = self

    @property
    def nested(self) -> bool:
        return self._nested

    @property
    def active(self) -> bool:
        return not (self._committed or self._rolled_back)

    def __getitem__(self, name: str) -> TransactionCollection:
        if self._nested:
            # Nested blocks operate on the outer transaction's snapshot.
            return TransactionCollection(name, self._outer)
        return TransactionCollection(name, self)

    def commit(self) -> None:
        if self._nested:
            return  # joins the outer transaction — outermost commit wins
        if self._committed or self._rolled_back:
            raise TransactionError("transaction already finished")
        db = self._db
        with db._lock:
            previous = db._data
            db._data = self._snapshot
            # Invalidate cached collections so they pick up the new data lists
            db._collections.clear()
            db._query_cache_clear()
            try:
                db._save()
            except Exception as e:
                # Write failed — restore the pre-transaction state.
                db._data = previous
                db._collections.clear()
                db._tx_depth = 0
                db._active_tx = None
                raise TransactionError(
                    f"commit failed, transaction rolled back: {e}"
                ) from e
            db._tx_depth = 0
            db._active_tx = None
            self._committed = True

    def rollback(self) -> None:
        if self._nested:
            return
        if self._committed or self._rolled_back:
            raise TransactionError("transaction already finished")
        with self._db._lock:
            self._db._tx_depth = 0
            self._db._active_tx = None
            self._snapshot = None
            self._rolled_back = True

    def __enter__(self) -> Transaction:
        return self

    def __exit__(self, exc_type: Any, exc_val: Any, exc_tb: Any) -> None:
        if self._nested:
            return  # outer transaction decides
        if exc_type is not None:
            if not self._committed and not self._rolled_back:
                self.rollback()
        elif not self._committed and not self._rolled_back:
            self.commit()


__all__ = ['Transaction', 'TransactionCollection']
