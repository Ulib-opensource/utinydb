"""Main UTinyDB class."""

from __future__ import annotations

import copy
import json
import threading
from typing import Any

from .collection import Collection
from .sql.parser import SQLError, parse_sql, SelectStmt, InsertStmt, UpdateStmt, DeleteStmt
from .sql.executor import SQLExecutor
from .storage import Storage


class UTinyDBError(Exception):
    pass


class UTinyDB:
    """Universal TinyDB — JSON file database with SQL support."""

    def __init__(self, path: str | None = None, *,
                 pretty: bool = True,
                 auto_save: bool = True,
                 backup: bool = False,
                 encoding: str = 'utf-8'):
        self._storage = Storage(path=path, pretty=pretty, backup=backup, encoding=encoding)
        self._auto_save_enabled = auto_save
        self._lock = threading.RLock()
        self._collections: dict[str, Collection] = {}

        try:
            self._data: dict[str, list[dict]] = self._storage.load()
        except json.JSONDecodeError as e:
            raise UTinyDBError(f"Invalid JSON in {path}: {e}") from e
        except PermissionError as e:
            raise UTinyDBError(f"Cannot open {path}: Permission denied") from e

        self._sql_executor = SQLExecutor(self)

    # ── Context manager ──

    def __enter__(self) -> UTinyDB:
        return self

    def __exit__(self, *args: Any) -> None:
        self.close()

    def close(self) -> None:
        self._save()

    # ── Collection access ──

    def collection(self, name: str) -> Collection:
        with self._lock:
            if name not in self._data:
                self._data[name] = []
            if name not in self._collections:
                self._collections[name] = Collection(name, self._data[name], self)
            return self._collections[name]

    def __getitem__(self, name: str) -> Collection:
        return self.collection(name)

    def collections(self) -> list[str]:
        return list(self._data.keys())

    def drop(self, name: str) -> None:
        with self._lock:
            self._data.pop(name, None)
            self._collections.pop(name, None)
            self._auto_save()

    # ── SQL ──

    def sql(self, query: str, *args: Any, **kwargs: Any) -> list[dict]:
        with self._lock:
            stmt = parse_sql(query)
            result = self._sql_executor.execute(stmt, args, kwargs)
            if isinstance(result, list):
                return result
            return [result] if result is not None else []

    def sql_one(self, query: str, *args: Any, **kwargs: Any) -> dict | None:
        results = self.sql(query, *args, **kwargs)
        return results[0] if results else None

    def sql_exec(self, query: str, *args: Any, **kwargs: Any) -> int:
        with self._lock:
            stmt = parse_sql(query)
            result = self._sql_executor.execute(stmt, args, kwargs)
            if isinstance(result, int):
                return result
            if isinstance(result, dict):
                return 1
            return 0

    # ── Transactions ──

    def transaction(self):
        from .transaction import Transaction
        return Transaction(self)

    def begin(self):
        from .transaction import Transaction
        return Transaction(self)

    # ── Persistence ──

    def save(self) -> None:
        self._save()

    def _save(self) -> None:
        with self._lock:
            self._storage.save(self._data)

    def _auto_save(self) -> None:
        if self._auto_save_enabled:
            self._save()

    def reload(self) -> None:
        with self._lock:
            self._data = self._storage.load()
            self._collections.clear()

    def export_to(self, path: str) -> None:
        s = Storage(path=path, pretty=self._storage.pretty, encoding=self._storage.encoding)
        s.save(copy.deepcopy(self._data))

    def import_from(self, path: str, replace: bool = False) -> None:
        s = Storage(path=path, encoding=self._storage.encoding)
        other = s.load()
        with self._lock:
            if replace:
                self._data.clear()
                self._collections.clear()
            for name, docs in other.items():
                if name not in self._data:
                    self._data[name] = []
                col = self.collection(name)
                for doc in docs:
                    doc_copy = {k: v for k, v in doc.items() if k != '_id'}
                    col.insert(doc_copy)
            self._auto_save()

    def size(self) -> int:
        return self._storage.size()
