"""In-memory index management."""

from __future__ import annotations

from typing import Any

from .errors import UniqueError
from .query import _resolve

__all__ = ['Index', 'UniqueError']


class Index:
    """In-memory index on one or more fields."""

    def __init__(self, fields: list[str], unique: bool = False):
        self.fields = fields
        self.unique = unique
        self._data: dict[Any, list[dict]] = {}

    def _key(self, doc: dict) -> Any:
        if len(self.fields) == 1:
            return _resolve(doc, self.fields[0])
        return tuple(_resolve(doc, f) for f in self.fields)

    def add(self, doc: dict) -> None:
        key = self._key(doc)
        if self.unique and key in self._data and self._data[key]:
            raise UniqueError(
                f"Unique constraint failed on field '{','.join(self.fields)}': "
                f"value {key!r} already exists"
            )
        self._data.setdefault(key, []).append(doc)

    def remove(self, doc: dict) -> None:
        key = self._key(doc)
        if key in self._data:
            self._data[key] = [d for d in self._data[key] if d is not doc and d.get('_id') != doc.get('_id')]
            if not self._data[key]:
                del self._data[key]

    def find(self, value: Any) -> list[dict]:
        return list(self._data.get(value, []))

    def clear(self) -> None:
        self._data.clear()

    def rebuild(self, docs: list[dict]) -> None:
        self._data.clear()
        for doc in docs:
            self.add(doc)
