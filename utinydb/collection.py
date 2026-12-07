"""Collection class — CRUD operations on a document list."""

from __future__ import annotations

import copy
import csv
import io
from typing import Any, Callable

from .hooks import HookManager
from .index import Index, UniqueError
from .operations import Operation
from .query import Query, _resolve


class Collection:
    """A named collection of documents stored as a list of dicts."""

    def __init__(self, name: str, data: list[dict], db: Any):
        self.name = name
        self._data = data
        self._db = db
        self._indexes: dict[str, Index] = {}
        self._hooks = HookManager()
        self._next_id = max((d.get('_id', 0) for d in data), default=0) + 1

    # -- hooks decorators --

    def before(self, operation: str) -> Callable:
        return self._hooks.before(operation)

    def after(self, operation: str) -> Callable:
        return self._hooks.after(operation)

    # -- index management --

    def create_index(self, fields: str | list[str]) -> None:
        if isinstance(fields, str):
            fields = [fields]
        key = ','.join(fields)
        idx = Index(fields, unique=False)
        idx.rebuild(self._data)
        self._indexes[key] = idx

    def create_unique_index(self, fields: str | list[str]) -> None:
        if isinstance(fields, str):
            fields = [fields]
        key = ','.join(fields)
        idx = Index(fields, unique=True)
        idx.rebuild(self._data)
        self._indexes[key] = idx

    def drop_index(self, fields: str | list[str]) -> None:
        if isinstance(fields, str):
            fields = [fields]
        key = ','.join(fields)
        self._indexes.pop(key, None)

    def indexes(self) -> list[dict]:
        result = []
        for key, idx in self._indexes.items():
            result.append({
                'field': key if ',' not in key else key.split(','),
                'unique': idx.unique,
            })
        return result

    def _rebuild_indexes(self) -> None:
        for idx in self._indexes.values():
            idx.rebuild(self._data)

    # -- INSERT --

    def insert(self, doc: dict) -> dict:
        doc = copy.deepcopy(doc)
        doc = self._hooks.run('before_insert', doc)
        doc['_id'] = self._next_id
        self._next_id += 1
        # Check unique indexes
        for idx in self._indexes.values():
            if idx.unique:
                idx.add(doc)
        self._data.append(doc)
        # Add to non-unique indexes
        for idx in self._indexes.values():
            if not idx.unique:
                idx.add(doc)
        self._db._auto_save()
        self._hooks.run('after_insert', doc)
        return copy.deepcopy(doc)

    def insert_many(self, docs: list[dict]) -> list[dict]:
        results = []
        for doc in docs:
            results.append(self.insert(doc))
        return results

    # -- FIND --

    def _match(self, doc: dict, condition: dict | Query | None) -> bool:
        if condition is None:
            return True
        if isinstance(condition, Query):
            return condition(doc)
        if isinstance(condition, dict):
            if not condition:
                return True
            for k, v in condition.items():
                if callable(v):
                    val = _resolve(doc, k)
                    if not v(val):
                        return False
                elif _resolve(doc, k) != v:
                    return False
            return True
        return False

    def _find_raw(self, condition: dict | Query | None = None) -> list[dict]:
        # Try to use index for dict equality queries
        if isinstance(condition, dict) and condition:
            for key_str, idx in self._indexes.items():
                fields = key_str.split(',')
                if len(fields) == 1 and fields[0] in condition and len(condition) == 1:
                    return [d for d in idx.find(condition[fields[0]]) if self._match(d, condition)]
            # For multi-field, check composite index
            cond_keys = sorted(condition.keys())
            cond_key_str = ','.join(cond_keys)
            if cond_key_str in self._indexes:
                idx = self._indexes[cond_key_str]
                lookup = tuple(condition[k] for k in cond_keys)
                return list(idx.find(lookup))

        return [d for d in self._data if self._match(d, condition)]

    def find(self, condition: dict | Query | None = None, *,
             order_by: str | list[str] | None = None,
             limit: int | None = None,
             offset: int | None = None,
             fields: list[str] | None = None,
             exclude: list[str] | None = None) -> list[dict]:
        results = self._find_raw(condition)
        results = [copy.deepcopy(d) for d in results]

        if order_by is not None:
            results = self._sort(results, order_by)

        if offset is not None:
            results = results[offset:]

        if limit is not None:
            results = results[:limit]

        if fields is not None:
            results = [self._project(d, fields) for d in results]
        elif exclude is not None:
            results = [self._exclude(d, exclude) for d in results]

        return results

    def find_one(self, condition: dict | Query | None = None, **kwargs: Any) -> dict | None:
        results = self.find(condition, limit=1, **kwargs)
        return results[0] if results else None

    def get(self, doc_id: int) -> dict | None:
        return self.find_one({'_id': doc_id})

    @staticmethod
    def _sort(docs: list[dict], order_by: str | list[str]) -> list[dict]:
        if isinstance(order_by, str):
            order_by = [order_by]

        def sort_key(doc: dict) -> tuple:
            keys = []
            for field in order_by:
                desc = field.startswith('-')
                name = field.lstrip('-')
                val = _resolve(doc, name)
                from .query import _MISSING
                if val is _MISSING:
                    val = None
                keys.append(val)
            return tuple(keys)

        # Sort step by step (reverse order of fields for stable multi-sort)
        result = list(docs)
        for field in reversed(order_by):
            desc = field.startswith('-')
            name = field.lstrip('-')
            from .query import _MISSING
            result.sort(
                key=lambda d, n=name: (_resolve(d, n) is _MISSING or _resolve(d, n) is None, _resolve(d, n) if _resolve(d, n) is not _MISSING and _resolve(d, n) is not None else ''),
                reverse=desc,
            )
        return result

    @staticmethod
    def _project(doc: dict, fields: list[str]) -> dict:
        result = {'_id': doc['_id']} if '_id' in doc else {}
        for f in fields:
            if f in doc:
                result[f] = doc[f]
        return result

    @staticmethod
    def _exclude(doc: dict, exclude: list[str]) -> dict:
        return {k: v for k, v in doc.items() if k not in exclude}

    # -- UPDATE --

    def update(self, condition: dict | Query, data: dict | Operation | list[Operation]) -> int:
        count = 0
        for doc in self._data:
            if self._match(doc, condition):
                self._apply_update(doc, data)
                count += 1
        if count > 0:
            self._rebuild_indexes()
            self._db._auto_save()
        return count

    def update_by_id(self, doc_id: int, data: dict | Operation | list[Operation]) -> bool:
        for doc in self._data:
            if doc.get('_id') == doc_id:
                self._apply_update(doc, data)
                self._rebuild_indexes()
                self._db._auto_save()
                return True
        return False

    def update_many(self, condition: dict | Query, data: dict | Operation | list[Operation]) -> int:
        return self.update(condition, data)

    def _apply_update(self, doc: dict, data: dict | Operation | list[Operation]) -> None:
        data = self._hooks.run('before_update', data)
        if isinstance(data, dict):
            doc.update(data)
        elif isinstance(data, Operation):
            data.apply(doc)
        elif isinstance(data, list):
            for op in data:
                op.apply(doc)
        self._hooks.run('after_update', doc)

    # -- UPSERT --

    def upsert(self, condition: dict, data: dict) -> dict:
        existing = self.find_one(condition)
        if existing:
            self.update_by_id(existing['_id'], data)
            return self.get(existing['_id'])
        return self.insert(data)

    # -- DELETE --

    def delete(self, condition: dict | Query) -> int:
        to_remove = [d for d in self._data if self._match(d, condition)]
        count = 0
        for doc in to_remove:
            self._hooks.run('before_delete', doc)
            self._data.remove(doc)
            for idx in self._indexes.values():
                idx.remove(doc)
            self._hooks.run('after_delete', doc)
            count += 1
        if count > 0:
            self._db._auto_save()
        return count

    def delete_by_id(self, doc_id: int) -> bool:
        return self.delete({'_id': doc_id}) > 0

    def delete_many(self, condition: dict | Query) -> int:
        return self.delete(condition)

    def clear(self) -> None:
        self._data.clear()
        for idx in self._indexes.values():
            idx.clear()
        self._db._auto_save()

    # -- AGGREGATIONS --

    def count(self, condition: dict | Query | None = None) -> int:
        if condition is None:
            return len(self._data)
        return len(self._find_raw(condition))

    def exists(self, condition: dict | Query) -> bool:
        return self.count(condition) > 0

    def min(self, field: str, condition: dict | Query | None = None) -> Any:
        docs = self._find_raw(condition)
        values = [_resolve(d, field) for d in docs]
        from .query import _MISSING
        values = [v for v in values if v is not _MISSING and v is not None]
        return min(values) if values else None

    def max(self, field: str, condition: dict | Query | None = None) -> Any:
        docs = self._find_raw(condition)
        values = [_resolve(d, field) for d in docs]
        from .query import _MISSING
        values = [v for v in values if v is not _MISSING and v is not None]
        return max(values) if values else None

    def avg(self, field: str, condition: dict | Query | None = None) -> float | None:
        docs = self._find_raw(condition)
        values = [_resolve(d, field) for d in docs]
        from .query import _MISSING
        values = [v for v in values if v is not _MISSING and v is not None]
        return sum(values) / len(values) if values else None

    def sum(self, field: str, condition: dict | Query | None = None) -> int | float:
        docs = self._find_raw(condition)
        values = [_resolve(d, field) for d in docs]
        from .query import _MISSING
        values = [v for v in values if v is not _MISSING and v is not None]
        return sum(values)

    def distinct(self, field: str, condition: dict | Query | None = None) -> list:
        docs = self._find_raw(condition)
        from .query import _MISSING
        seen = []
        for d in docs:
            v = _resolve(d, field)
            if v is not _MISSING and v not in seen:
                seen.append(v)
        return seen

    def group_by(self, field: str, *, count: bool = False,
                 avg: str | None = None, sum: str | None = None,
                 min: str | None = None, max: str | None = None,
                 where: dict | Query | None = None) -> list[dict]:
        docs = self._find_raw(where)
        groups: dict[Any, list[dict]] = {}
        for d in docs:
            key = _resolve(d, field)
            groups.setdefault(key, []).append(d)

        result = []
        for key, group_docs in groups.items():
            row = {field: key}
            if count:
                row['count'] = len(group_docs)
            if avg is not None:
                vals = [_resolve(d, avg) for d in group_docs]
                from .query import _MISSING
                vals = [v for v in vals if v is not _MISSING and v is not None]
                row[f'avg_{avg}'] = builtins_sum(vals) / len(vals) if vals else None
            if sum is not None:
                vals = [_resolve(d, sum) for d in group_docs]
                from .query import _MISSING
                vals = [v for v in vals if v is not _MISSING and v is not None]
                row[f'sum_{sum}'] = builtins_sum(vals)
            if min is not None:
                vals = [_resolve(d, min) for d in group_docs]
                from .query import _MISSING
                vals = [v for v in vals if v is not _MISSING and v is not None]
                row[f'min_{min}'] = builtins_min(vals) if vals else None
            if max is not None:
                vals = [_resolve(d, max) for d in group_docs]
                from .query import _MISSING
                vals = [v for v in vals if v is not _MISSING and v is not None]
                row[f'max_{max}'] = builtins_max(vals) if vals else None
            result.append(row)
        return result

    # -- EXPORT --

    def to_list(self) -> list[dict]:
        return copy.deepcopy(self._data)

    def to_csv(self, path: str) -> None:
        if not self._data:
            with open(path, 'w', newline='') as f:
                pass
            return
        all_keys: list[str] = []
        for d in self._data:
            for k in d:
                if k not in all_keys:
                    all_keys.append(k)
        with open(path, 'w', newline='', encoding='utf-8') as f:
            writer = csv.DictWriter(f, fieldnames=all_keys)
            writer.writeheader()
            writer.writerows(self._data)

    def from_list(self, data: list[dict]) -> list[dict]:
        return self.insert_many(data)


# Avoid shadowing builtins
import builtins as _builtins
builtins_sum = _builtins.sum
builtins_min = _builtins.min
builtins_max = _builtins.max
