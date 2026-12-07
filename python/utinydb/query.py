"""Fluent query API (where() and operators)."""

from __future__ import annotations

import re
from typing import Any, Callable


def _resolve(doc: dict, key: str) -> Any:
    """Resolve a dot-notation key on a document."""
    parts = key.split('.')
    val = doc
    for p in parts:
        if isinstance(val, dict) and p in val:
            val = val[p]
        else:
            return _MISSING
    return val


_MISSING = object()


class Query:
    """Fluent query builder returned by where()."""

    def __init__(self, field: str | None = None):
        self._field = field
        self._test_fn: Callable[[dict], bool] | None = None

    # -- TinyDB-style access: User.name / User['name']['city'] --

    def __getattr__(self, name: str) -> "Query":
        if name.startswith('_'):
            raise AttributeError(name)
        # TinyDB: User = Query(); User.name == 'Alice'
        if self._field is None:
            return Query(name)
        return Query(f"{self._field}.{name}")

    def __getitem__(self, key: Any) -> "Query":
        if self._field is None:
            return Query(str(key))
        return Query(f"{self._field}.{key}")

    # -- internal helpers --

    def _make(self, fn: Callable[[dict], bool]) -> Query:
        q = Query(self._field)
        q._test_fn = fn
        return q

    def __call__(self, doc: dict) -> bool:
        if self._test_fn is None:
            raise RuntimeError("Query not fully constructed")
        return self._test_fn(doc)

    # -- comparison operators --

    def __eq__(self, other: Any) -> Query:  # type: ignore[override]
        field = self._field
        return self._make(lambda doc, f=field, o=other: _resolve(doc, f) == o)

    def __ne__(self, other: Any) -> Query:  # type: ignore[override]
        field = self._field
        return self._make(lambda doc, f=field, o=other: _resolve(doc, f) != o and _resolve(doc, f) is not _MISSING)

    def __gt__(self, other: Any) -> Query:
        field = self._field
        def _fn(doc, f=field, o=other):
            v = _resolve(doc, f)
            if v is _MISSING:
                return False
            try:
                return v > o
            except TypeError:
                return False  # incomparable types never match (documented)
        return self._make(_fn)

    def __ge__(self, other: Any) -> Query:
        field = self._field
        def _fn(doc, f=field, o=other):
            v = _resolve(doc, f)
            if v is _MISSING:
                return False
            try:
                return v >= o
            except TypeError:
                return False
        return self._make(_fn)

    def __lt__(self, other: Any) -> Query:
        field = self._field
        def _fn(doc, f=field, o=other):
            v = _resolve(doc, f)
            if v is _MISSING:
                return False
            try:
                return v < o
            except TypeError:
                return False
        return self._make(_fn)

    def __le__(self, other: Any) -> Query:
        field = self._field
        def _fn(doc, f=field, o=other):
            v = _resolve(doc, f)
            if v is _MISSING:
                return False
            try:
                return v <= o
            except TypeError:
                return False
        return self._make(_fn)

    # -- string operators --

    def contains(self, substr: str) -> Query:
        field = self._field
        def _fn(doc, f=field, s=substr):
            v = _resolve(doc, f)
            return isinstance(v, str) and s in v
        return self._make(_fn)

    def startswith(self, prefix: str) -> Query:
        field = self._field
        def _fn(doc, f=field, p=prefix):
            v = _resolve(doc, f)
            return isinstance(v, str) and v.startswith(p)
        return self._make(_fn)

    def endswith(self, suffix: str) -> Query:
        field = self._field
        def _fn(doc, f=field, s=suffix):
            v = _resolve(doc, f)
            return isinstance(v, str) and v.endswith(s)
        return self._make(_fn)

    def matches(self, pattern: str) -> Query:
        field = self._field
        compiled = re.compile(pattern)
        return self._make(lambda doc, f=field, r=compiled: bool(r.search(str(_resolve(doc, f)))))

    # -- list/set operators --

    def is_in(self, values: list) -> Query:
        field = self._field
        return self._make(lambda doc, f=field, v=values: _resolve(doc, f) in v)

    def not_in(self, values: list) -> Query:
        field = self._field
        def _fn(doc, f=field, v=values):
            val = _resolve(doc, f)
            return val is not _MISSING and val not in v
        return self._make(_fn)

    def has_item(self, item: Any) -> Query:
        field = self._field
        def _fn(doc, f=field, i=item):
            val = _resolve(doc, f)
            return isinstance(val, (list, set)) and i in val
        return self._make(_fn)

    def has_all(self, items: list) -> Query:
        field = self._field
        def _fn(doc, f=field, it=items):
            val = _resolve(doc, f)
            return isinstance(val, (list, set)) and all(i in val for i in it)
        return self._make(_fn)

    def has_any(self, items: list) -> Query:
        field = self._field
        def _fn(doc, f=field, it=items):
            val = _resolve(doc, f)
            return isinstance(val, (list, set)) and any(i in val for i in it)
        return self._make(_fn)

    # -- null / existence --

    def is_null(self) -> Query:
        field = self._field
        def _fn(doc, f=field):
            val = _resolve(doc, f)
            return val is None or val is _MISSING
        return self._make(_fn)

    def is_not_null(self) -> Query:
        field = self._field
        def _fn(doc, f=field):
            val = _resolve(doc, f)
            return val is not None and val is not _MISSING
        return self._make(_fn)

    def exists(self) -> Query:
        field = self._field
        return self._make(lambda doc, f=field: _resolve(doc, f) is not _MISSING)

    def not_exists(self) -> Query:
        field = self._field
        return self._make(lambda doc, f=field: _resolve(doc, f) is _MISSING)

    # -- range --

    def between(self, low: Any, high: Any) -> Query:
        field = self._field
        def _fn(doc, f=field, lo=low, hi=high):
            val = _resolve(doc, f)
            if val is _MISSING:
                return False
            try:
                return lo <= val <= hi
            except TypeError:
                return False
        return self._make(_fn)

    # -- custom test --

    def test(self, fn: Callable[[Any], bool]) -> Query:
        field = self._field
        def _fn(doc, f=field, callback=fn):
            val = _resolve(doc, f)
            return val is not _MISSING and callback(val)
        return self._make(_fn)

    # -- logical combinators --

    def __and__(self, other: Query) -> Query:
        left, right = self, other
        return Query()._make(lambda doc, l=left, r=right: l(doc) and r(doc))

    def __or__(self, other: Query) -> Query:
        left, right = self, other
        return Query()._make(lambda doc, l=left, r=right: l(doc) or r(doc))

    def __invert__(self) -> Query:
        original = self
        return Query()._make(lambda doc, o=original: not o(doc))


def where(field: str) -> Query:
    """Create a fluent query on a field."""
    return Query(field)


# TinyDB-compatible attribute/item chaining is added to Query below.
