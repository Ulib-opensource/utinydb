"""Optional query result cache.

Enabled with ``UTinyDB(..., query_cache=True, cache_size=N)``.

* Only dict conditions are cached (fluent ``Query`` objects are built
  fresh on every call and have no stable key).
* The cache is invalidated automatically after any insert, update, delete,
  clear, import or SQL mutation on the affected collection.
* Results are deep-copied on get/put so callers can never mutate the
  cache by accident.
* ``max_size`` bounds the number of entries (oldest evicted first).
"""

from __future__ import annotations

import copy
from collections import OrderedDict
from typing import Any


class QueryCache:
    """Small LRU-ish cache keyed by (collection, condition, options)."""

    def __init__(self, max_size: int = 128):
        if max_size < 1:
            raise ValueError("cache_size must be >= 1")
        self.max_size = max_size
        self.enabled = True
        self._store: OrderedDict[tuple, Any] = OrderedDict()
        self.hits = 0
        self.misses = 0

    def _key(self, collection: str, condition: Any, options: tuple) -> tuple | None:
        if not isinstance(condition, dict):
            return None
        try:
            cond_key = repr(condition)
        except Exception:
            return None
        return (collection, cond_key, options)

    def get(self, collection: str, condition: Any, options: tuple) -> list[dict] | None:
        if not self.enabled:
            return None
        key = self._key(collection, condition, options)
        if key is None:
            return None
        if key in self._store:
            self._store.move_to_end(key)
            self.hits += 1
            return copy.deepcopy(self._store[key])
        self.misses += 1
        return None

    def put(self, collection: str, condition: Any, options: tuple,
            result: list[dict]) -> None:
        if not self.enabled:
            return
        key = self._key(collection, condition, options)
        if key is None:
            return
        self._store[key] = copy.deepcopy(result)
        self._store.move_to_end(key)
        while len(self._store) > self.max_size:
            self._store.popitem(last=False)

    def invalidate(self, collection: str | None = None) -> None:
        """Drop entries for one collection, or everything if None."""
        if collection is None:
            self._store.clear()
            return
        for key in [k for k in self._store if k[0] == collection]:
            del self._store[key]

    def clear(self) -> None:
        self._store.clear()

    def __len__(self) -> int:
        return len(self._store)


__all__ = ['QueryCache']
