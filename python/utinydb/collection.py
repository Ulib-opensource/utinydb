"""Collection class — CRUD operations on a document list."""

from __future__ import annotations

import copy
import csv
import io
import re
from typing import Any, Callable

from .errors import QueryError, UniqueError
from .hooks import HookManager
from .index import Index
from .operations import Operation, RenameField, Set, Unset
from .paths import _MISSING, del_path, get_path, set_path
from .query import Query, _resolve
from .schema import ForeignKey, Schema


class Collection:
    """A named collection of documents stored as a list of dicts."""

    def __init__(self, name: str, data: list[dict], db: Any):
        self.name = name
        self._data = data
        self._db = db
        self._indexes: dict[str, Index] = {}
        self._hooks = HookManager()
        self._schema = Schema()
        self._next_id = self._compute_next_id(data)
        self._restore_indexes()

    @staticmethod
    def _compute_next_id(data: list[dict]) -> int:
        max_id = 0
        for d in data:
            v = d.get('_id', 0)
            if isinstance(v, int) and not isinstance(v, bool) and v > max_id:
                max_id = v
        return max_id + 1

    def _restore_indexes(self) -> None:
        """Rebuild indexes declared in db._meta (persisted index registry)."""
        meta = getattr(self._db, '_meta', None)
        if not meta:
            return
        for spec in meta.get('indexes', {}).get(self.name, []):
            fields = spec.get('fields') or []
            if not fields:
                continue
            idx = Index(list(fields), unique=bool(spec.get('unique')))
            idx.rebuild(self._data)  # UniqueError -> ConstraintError on bad file
            self._indexes[','.join(fields)] = idx

    def _persist_indexes(self) -> None:
        meta = getattr(self._db, '_meta', None)
        if meta is None:
            return
        meta.setdefault('indexes', {})[self.name] = [
            {'fields': list(idx.fields), 'unique': idx.unique}
            for idx in self._indexes.values()
        ]

    def _changed(self) -> None:
        """Notify the database that this collection changed (cache invalidation)."""
        inv = getattr(self._db, '_invalidate_cache', None)
        if callable(inv):
            inv(self.name)

    # -- hooks decorators --

    def before(self, operation: str) -> Callable:
        return self._hooks.before(operation)

    def after(self, operation: str) -> Callable:
        return self._hooks.after(operation)

    # -- schema / constraints --

    def schema(self, spec: dict[str, Any]) -> "Collection":
        """Declare an optional validation schema (session-level, not persisted)."""
        for field, rule in spec.items():
            self._schema.add_field(field, rule)
        return self

    def foreign_key(self, field: str, ref_collection: str,
                    ref_field: str = '_id') -> "Collection":
        """Declare a light foreign key validated on insert/update."""
        self._schema.add_fk(ForeignKey(field, ref_collection, ref_field))
        return self

    def schema_fields(self) -> list[str]:
        return self._schema.fields()

    # -- index management --

    def create_index(self, fields: str | list[str]) -> None:
        if isinstance(fields, str):
            fields = [fields]
        key = ','.join(fields)
        idx = Index(fields, unique=False)
        idx.rebuild(self._data)
        self._indexes[key] = idx
        self._persist_indexes()

    def create_unique_index(self, fields: str | list[str]) -> None:
        if isinstance(fields, str):
            fields = [fields]
        key = ','.join(fields)
        idx = Index(fields, unique=True)
        idx.rebuild(self._data)  # raises UniqueError if data already violates
        self._indexes[key] = idx
        self._persist_indexes()

    def drop_index(self, fields: str | list[str]) -> None:
        if isinstance(fields, str):
            fields = [fields]
        key = ','.join(fields)
        self._indexes.pop(key, None)
        self._persist_indexes()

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

    def insert(self, doc: dict, preserve_id: bool = False) -> dict:
        """Insert a document.

        The ``_id`` field is managed by UTinyDB: a user-supplied ``_id`` is
        ignored and replaced by the next auto-increment value, unless
        ``preserve_id=True`` (used by import paths) and the supplied id is a
        positive integer.
        """
        if not isinstance(doc, dict):
            raise QueryError(f"insert expects a dict, got {type(doc).__name__}")
        doc = copy.deepcopy(doc)
        doc = self._hooks.run('before_insert', doc)

        new_id: int | None = None
        if preserve_id:
            given = doc.get('_id')
            if isinstance(given, int) and not isinstance(given, bool) and given >= 1:
                new_id = given
        doc['_id'] = new_id if new_id is not None else self._next_id
        if new_id is not None:
            self._next_id = max(self._next_id, new_id + 1)
        else:
            self._next_id += 1

        if self._schema:
            self._schema.validate_insert(self._db, doc, inserting=True)

        # Check unique indexes first — raise before mutating any index state
        for idx in self._indexes.values():
            if idx.unique:
                idx.add(doc)
        self._data.append(doc)
        # Add to non-unique indexes
        for idx in self._indexes.values():
            if not idx.unique:
                idx.add(doc)

        self._db._auto_save()
        self._changed()
        self._hooks.run('after_insert', doc)
        return copy.deepcopy(doc)

    def insert_many(self, docs: list[dict], preserve_id: bool = False) -> list[dict]:
        results = []
        for doc in docs:
            results.append(self.insert(doc, preserve_id=preserve_id))
        return results

    # -- TinyDB-compatible aliases --

    def all(self) -> list[dict]:
        """Return every document (TinyDB ``Table.all``)."""
        return self.find()

    def search(self, condition: dict | Query | None = None, **kwargs: Any) -> list[dict]:
        """TinyDB ``Table.search`` — alias of :meth:`find`."""
        return self.find(condition, **kwargs)

    def remove(self, condition: dict | Query) -> int:
        """TinyDB ``Table.remove`` — alias of :meth:`delete`."""
        return self.delete(condition)

    def truncate(self) -> None:
        """TinyDB ``Table.truncate`` — alias of :meth:`clear`."""
        self.clear()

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
        raise QueryError(
            f"Invalid condition type: {type(condition).__name__} "
            "(expected dict or Query)"
        )

    def _find_raw(self, condition: dict | Query | None = None) -> list[dict]:
        # Try to use index for dict equality queries
        if isinstance(condition, dict) and condition:
            for key_str, idx in self._indexes.items():
                fields = key_str.split(',')
                if len(fields) == 1 and fields[0] in condition and len(condition) == 1:
                    return [d for d in idx.find(condition[fields[0]]) if self._match(d, condition)]
            # For multi-field, check composite index (any field order)
            cond_keys = sorted(condition.keys())
            cond_key_str = ','.join(cond_keys)
            if cond_key_str in self._indexes:
                idx = self._indexes[cond_key_str]
                lookup = tuple(condition[k] for k in cond_keys)
                return list(idx.find(lookup))
            for key_str, idx in self._indexes.items():
                key_fields = key_str.split(',')
                if len(key_fields) == len(cond_keys) and set(key_fields) == set(cond_keys):
                    lookup = tuple(condition[k] for k in key_fields)
                    return list(idx.find(lookup))

        return [d for d in self._data if self._match(d, condition)]

    def find(self, condition: dict | Query | None = None, *,
             order_by: str | list[str] | None = None,
             limit: int | None = None,
             offset: int | None = None,
             fields: list[str] | None = None,
             exclude: list[str] | None = None) -> list[dict]:
        cache = getattr(self._db, '_query_cache', None)
        options = (order_by, limit, offset, fields, exclude)
        if cache is not None and isinstance(condition, dict):
            hit = cache.get(self.name, condition, options)
            if hit is not None:
                return hit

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

        if cache is not None and isinstance(condition, dict):
            cache.put(self.name, condition, options, results)
        return results

    def find_one(self, condition: dict | Query | None = None, **kwargs: Any) -> dict | None:
        results = self.find(condition, limit=1, **kwargs)
        return results[0] if results else None

    def get(self, doc_id: int) -> dict | None:
        """Fetch a document by its ``_id`` (== TinyDB ``doc_id``)."""
        return self.find_one({'_id': doc_id})

    @staticmethod
    def _sort_key_value(val: Any) -> tuple:
        """Total order across types: None < numbers < strings < other.

        Never raises TypeError (mixed types compare by rank).
        """
        from decimal import Decimal
        if val is _MISSING or val is None:
            return (0, 0)
        if isinstance(val, bool):
            return (1, int(val))
        if isinstance(val, (int, float, Decimal)):
            try:
                return (1, float(val))
            except (TypeError, OverflowError):
                return (1, 0.0)
        if isinstance(val, str):
            return (2, val)
        if hasattr(val, 'isoformat'):
            # datetime/date/time: isoformat str compare avoids naive/aware TypeError
            try:
                return (3, val.isoformat())
            except Exception:
                pass
        if isinstance(val, (bytes, bytearray)):
            return (4, bytes(val).hex())
        if isinstance(val, (list, tuple)):
            return (5, repr(val))
        if isinstance(val, dict):
            return (6, repr(val))
        return (7, repr(val))

    @staticmethod
    def _sort(docs: list[dict], order_by: str | list[str]) -> list[dict]:
        if isinstance(order_by, str):
            order_by = [order_by]

        result = list(docs)
        for field in reversed(order_by):
            desc = field.startswith('-')
            name = field.lstrip('-')
            result.sort(
                key=lambda d, n=name: Collection._sort_key_value(_resolve(d, n)),
                reverse=desc,
            )
        return result

    @staticmethod
    def _project(doc: dict, fields: list[str]) -> dict:
        result: dict = {'_id': doc['_id']} if '_id' in doc else {}
        for f in fields:
            if '.' in f:
                val = get_path(doc, f, _MISSING)
                if val is not _MISSING:
                    set_path(result, f, val)
            elif f in doc:
                result[f] = doc[f]
        return result

    @staticmethod
    def _exclude(doc: dict, exclude: list[str]) -> dict:
        result = dict(doc)
        for f in exclude:
            if '.' in f:
                del_path(result, f)
            else:
                result.pop(f, None)
        return result

    # -- UPDATE --

    @staticmethod
    def _ensure_id_immutable(data: Any) -> None:
        """Reject any attempt to modify the immutable ``_id`` field."""
        candidates: list[Any] = []
        if isinstance(data, dict):
            candidates = [data]
        elif isinstance(data, Operation):
            candidates = [data]
        elif isinstance(data, list):
            candidates = data
        for item in candidates:
            if isinstance(item, dict) and '_id' in item:
                raise QueryError("_id is immutable and cannot be updated")
            if isinstance(item, Operation):
                if getattr(item, 'field', None) == '_id':
                    raise QueryError("_id is immutable and cannot be updated")
                if isinstance(item, RenameField) and item.new_name == '_id':
                    raise QueryError("_id is immutable and cannot be updated")

    def update(self, condition: dict | Query, data: dict | Operation | list[Operation]) -> int:
        self._ensure_id_immutable(data)
        count = 0
        for doc in self._data:
            if self._match(doc, condition):
                self._apply_update(doc, data)
                count += 1
        if count > 0:
            self._rebuild_indexes()
            self._db._auto_save()
            self._changed()
        return count

    def update_by_id(self, doc_id: int, data: dict | Operation | list[Operation]) -> bool:
        self._ensure_id_immutable(data)
        for doc in self._data:
            if doc.get('_id') == doc_id:
                self._apply_update(doc, data)
                self._rebuild_indexes()
                self._db._auto_save()
                self._changed()
                return True
        return False

    def update_many(self, condition: dict | Query, data: dict | Operation | list[Operation]) -> int:
        return self.update(condition, data)

    def _apply_update(self, doc: dict, data: dict | Operation | list[Operation]) -> None:
        """Apply ``data`` to ``doc`` in place (identity preserved for indexes).

        The change is built on a copy first: hooks run, the schema validates
        the prospective document, and only then is the real document
        replaced — a rejected update never leaves a half-modified doc.
        """
        self._ensure_id_immutable(data)
        data = self._hooks.run('before_update', data)

        candidate = copy.deepcopy(doc)
        if isinstance(data, dict):
            for k, v in data.items():
                if '.' in k:
                    set_path(candidate, k, v)
                else:
                    candidate[k] = v
        elif isinstance(data, Operation):
            data.apply(candidate)
        elif isinstance(data, list):
            for op in data:
                if not isinstance(op, Operation):
                    raise QueryError(f"invalid operation: {type(op).__name__}")
                op.apply(candidate)
        else:
            raise QueryError(f"invalid update payload: {type(data).__name__}")

        if self._schema:
            self._schema.validate_update(self._db, candidate)

        # Commit in place (keeps object identity for indexes / delete)
        doc.clear()
        doc.update(candidate)
        self._hooks.run('after_update', doc)

    # -- UPSERT --

    def upsert(self, condition: dict, data: dict) -> dict:
        existing = self.find_one(condition)
        if existing:
            payload = {k: v for k, v in data.items() if k != '_id'} if isinstance(data, dict) else data
            self.update_by_id(existing['_id'], payload)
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
            self._changed()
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
        self._changed()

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
        values = [v for v in values if v is not _MISSING and v is not None]
        return min(values) if values else None

    def max(self, field: str, condition: dict | Query | None = None) -> Any:
        docs = self._find_raw(condition)
        values = [_resolve(d, field) for d in docs]
        values = [v for v in values if v is not _MISSING and v is not None]
        return max(values) if values else None

    def avg(self, field: str, condition: dict | Query | None = None) -> float | None:
        docs = self._find_raw(condition)
        values = [_resolve(d, field) for d in docs]
        values = [v for v in values if v is not _MISSING and v is not None]
        return sum(values) / len(values) if values else None

    def sum(self, field: str, condition: dict | Query | None = None) -> int | float:
        docs = self._find_raw(condition)
        values = [_resolve(d, field) for d in docs]
        values = [v for v in values if v is not _MISSING and v is not None]
        return sum(values)

    def distinct(self, field: str, condition: dict | Query | None = None) -> list:
        docs = self._find_raw(condition)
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
                vals = [v for v in vals if v is not _MISSING and v is not None]
                row[f'avg_{avg}'] = builtins_sum(vals) / len(vals) if vals else None
            if sum is not None:
                vals = [_resolve(d, sum) for d in group_docs]
                vals = [v for v in vals if v is not _MISSING and v is not None]
                row[f'sum_{sum}'] = builtins_sum(vals)
            if min is not None:
                vals = [_resolve(d, min) for d in group_docs]
                vals = [v for v in vals if v is not _MISSING and v is not None]
                row[f'min_{min}'] = builtins_min(vals) if vals else None
            if max is not None:
                vals = [_resolve(d, max) for d in group_docs]
                vals = [v for v in vals if v is not _MISSING and v is not None]
                row[f'max_{max}'] = builtins_max(vals) if vals else None
            result.append(row)
        return result

    # -- EXPORT / IMPORT --

    def to_list(self) -> list[dict]:
        return copy.deepcopy(self._data)

    # -- CSV (RFC 4180) --
    #
    # Export/import conforme RFC 4180 (BCP 13) + rfc4180-bis :
    #   - ecriture CRLF, header optionnel, espaces = donnees (jamais de trim)
    #   - quoting minimal : guillemets si delimiteur/"/CR/LF ; "" pour un "
    #   - lecture : CRLF/LF/CR, BOM ignore, lignes vides ignorees,
    #     dernier record sans fin de ligne accepte
    #   - UTF-8, delimiteur configurable ("," par defaut)
    # Inference de types a l'import (infer_types=True, defaut) :
    #   - cellule vide non quotee -> None ; true/false -> bool ;
    #     entier sans zero initial -> int ; float (fraction/exposant) -> float
    #   - champ QUOTE -> toujours str (preserve "007", "", "30")
    # Force-quote a l'export : les chaines qui ressemblent a null/bool/int/
    # float sont quotees pour que le roundtrip preserve les types.
    # Anti CSV-injection (OWASP ASVS V1.2.10) : escape_formulas=True prefixe
    # "'" sur les chaines commençant par = + - @ tab CR LF (nombres intacts).
    # Import atomique : tout le fichier est parse d'abord ; toute erreur
    # structurelle -> -1, collection inchangee.

    @staticmethod
    def _csv_looks_scalar(s: str) -> bool:
        """True when an unquoted cell with this text would NOT stay a string."""
        if s == '' or s in ('true', 'false', 'True', 'False'):
            return True
        if re.fullmatch(r'-?(0|[1-9][0-9]*)', s) is not None:
            return True
        if re.fullmatch(r'-?(0|[1-9][0-9]*)(\.\d+)?([eE][+-]?\d+)?', s) \
                and ('.' in s or 'e' in s or 'E' in s):
            return True
        # Python legacy: literal_eval-ish cells (dict/list/quoted repr)
        return s[:1] in ('{', '[', "'")

    def _csv_format_cell(self, v: Any, delimiter: str,
                         escape_formulas: bool) -> str:
        """Format one value as a CSV cell (raw, quoting applied)."""
        if v is None:
            return ''
        if isinstance(v, bool):          # before int: bool is an int subclass
            return 'true' if v else 'false'
        if isinstance(v, int):
            return str(v)
        if isinstance(v, float):
            if v != v or v in (float('inf'), float('-inf')):
                return ''                # non-finite -> empty cell
            return repr(v)
        if isinstance(v, (dict, list)):
            s = _jsonish(v)              # legacy: render containers as JSON
        elif isinstance(v, (bytes, bytearray)):
            s = repr(bytes(v))
        else:
            s = str(v)
        if escape_formulas and s[:1] in ('=', '+', '-', '@', '\t', '\r', '\n'):
            s = "'" + s                  # OWASP ASVS V1.2.10
        needs_quote = (delimiter in s or '"' in s or '\n' in s or '\r' in s
                       or self._csv_looks_scalar(s))
        if needs_quote:
            return '"' + s.replace('"', '""') + '"'
        return s

    def _csv_columns(self) -> list[str]:
        """Union of fields in first-appearance order, _id pinned first."""
        keys: list[str] = []
        has_id = False
        for d in self._data:
            if '_id' in d:
                has_id = True
            for k in d:
                if k != '_id' and k not in keys:
                    keys.append(k)
        return (['_id'] if has_id else []) + keys

    def to_csv_string(self, *, delimiter: str = ',', header: bool = True,
                      escape_formulas: bool = False, bom: bool = False) -> str:
        """Render the collection as RFC 4180 CSV text (CRLF endings)."""
        cols = self._csv_columns()
        out = []
        if bom:
            out.append('\ufeff')
        if header and cols:
            out.append(delimiter.join(
                self._csv_format_cell(c, delimiter, False) for c in cols))
            out.append('\r\n')
        for d in self._data:
            cells = [self._csv_format_cell(d.get(c), delimiter, escape_formulas)
                     for c in cols]
            out.append(delimiter.join(cells))
            out.append('\r\n')
        return ''.join(out)

    def to_csv(self, path: str, encoding: str = 'utf-8', *,
               delimiter: str = ',', header: bool = True,
               escape_formulas: bool = False, bom: bool = False) -> None:
        """Export the collection to a CSV file (UTF-8, CRLF, RFC 4180).

        Raises OSError on I/O failure (Python idiom; other builds return
        a bool status).
        """
        text = self.to_csv_string(delimiter=delimiter, header=header,
                                  escape_formulas=escape_formulas, bom=bom)
        enc = 'utf-8-sig' if bom else encoding
        with open(path, 'w', newline='', encoding=enc) as f:
            f.write(text)

    @staticmethod
    def _csv_parse_records(text: str, delimiter: str
                           ) -> list[list[tuple[str, bool]]] | None:
        """Parse CSV text into records of (value, was_quoted) cells.

        Returns None on a structural error (unterminated quote).
        """
        if text.startswith('\ufeff'):
            text = text[1:]
        n = len(text)
        i = 0
        records: list[list[tuple[str, bool]]] = []
        while i < n:
            c = text[i]
            if c in '\r\n':                 # blank line: skip
                if c == '\r':
                    i += 1
                    if i < n and text[i] == '\n':
                        i += 1
                else:
                    i += 1
                continue
            fields: list[tuple[str, bool]] = []
            while True:
                if i < n and text[i] == '"':
                    i += 1
                    buf: list[str] = []
                    closed = False
                    while i < n:
                        if text[i] == '"':
                            if i + 1 < n and text[i + 1] == '"':
                                buf.append('"')
                                i += 2
                                continue
                            i += 1
                            closed = True
                            break
                        buf.append(text[i])
                        i += 1
                    if not closed:
                        return None           # unterminated quoted field
                    # lenient: swallow stray chars after the closing quote
                    while i < n and text[i] not in (delimiter, '\r', '\n'):
                        i += 1
                    fields.append((''.join(buf), True))
                else:
                    buf = []
                    while i < n and text[i] != delimiter and text[i] not in '\r\n':
                        buf.append(text[i])
                        i += 1
                    fields.append((''.join(buf), False))
                if i < n and text[i] == delimiter:
                    i += 1
                    continue
                break
            records.append(fields)
            if i < n:
                if text[i] == '\r':
                    i += 1
                    if i < n and text[i] == '\n':
                        i += 1
                elif text[i] == '\n':
                    i += 1
        return records

    @staticmethod
    def _csv_cell_value(raw: str, quoted: bool, infer: bool) -> Any:
        if quoted:
            return raw                    # quoted field is always a string
        if raw == '':
            return None                   # unquoted empty cell = null
        if not infer:
            return raw
        if raw in ('true', 'True'):
            return True
        if raw in ('false', 'False'):
            return False
        if re.fullmatch(r'-?(0|[1-9][0-9]*)', raw) is not None:
            try:
                iv = int(raw)
                if -(2 ** 63) <= iv < 2 ** 63:
                    return iv
            except ValueError:
                pass
        if re.fullmatch(r'-?(0|[1-9][0-9]*)(\.\d+)?([eE][+-]?\d+)?', raw) \
                and ('.' in raw or 'e' in raw or 'E' in raw):
            try:
                fv = float(raw)
                if fv == fv and fv not in (float('inf'), float('-inf')):
                    return fv
            except ValueError:
                pass
        return raw

    def from_csv_string(self, text: str, *, delimiter: str = ',',
                        header: bool = True, infer_types: bool = True,
                        mode: str = 'merge') -> int:
        """Import CSV text. Returns rows processed, or -1 on a structural
        error (collection left unchanged). Header row required."""
        if mode not in ('merge', 'upsert', 'replace'):
            raise QueryError(f"invalid import mode: {mode!r}")
        records = self._csv_parse_records(text, delimiter)
        if records is None:
            return -1
        if not records:
            return 0                      # empty file = nothing to import
        if not header:
            return -1                     # header required (documented)
        header_cells = records[0]
        cols: list[str] = []
        for raw, _quoted in header_cells:
            if raw == '' or raw in cols:
                return -1                 # empty or duplicate column name
            cols.append(raw)
        rows: list[dict] = []
        # _id policy: keep valid file ids unless already taken; auto rows
        # get an explicit id so nothing can collide (atomic, deterministic)
        assigned: set[int] = set()
        if mode == 'replace':
            next_id = 1
        else:
            existing = [d['_id'] for d in self._data
                        if isinstance(d.get('_id'), int)
                        and not isinstance(d.get('_id'), bool)]
            next_id = max(existing, default=0) + 1
        for rec in records[1:]:
            if len(rec) > len(cols):
                return -1                 # too many cells: structural error
            doc: dict = {}
            for idx, col in enumerate(cols):
                if idx < len(rec):
                    doc[col] = self._csv_cell_value(rec[idx][0], rec[idx][1],
                                                    infer_types)
                else:
                    doc[col] = None       # short row: missing cells = null
            given = doc.get('_id')
            if (isinstance(given, int) and not isinstance(given, bool)
                    and 1 <= given <= 2147483647 and given not in assigned):
                assigned.add(given)
                next_id = max(next_id, given + 1)
            else:
                doc['_id'] = next_id      # auto (invalid/duplicate id)
                assigned.add(next_id)
                next_id += 1
            rows.append(doc)
        return self._import_rows(rows, mode=mode, preserve_id=True)

    def from_csv(self, path: str, encoding: str = 'utf-8',
                 mode: str = 'merge', *, delimiter: str = ',',
                 header: bool = True, infer_types: bool = True) -> int:
        """Import CSV rows from a file. Returns rows processed, or -1 on a
        structural error / unreadable file (collection left unchanged)."""
        try:
            with open(path, 'r', encoding=encoding, newline='') as f:
                text = f.read()
        except (OSError, UnicodeDecodeError):
            return -1
        return self.from_csv_string(text, delimiter=delimiter, header=header,
                                    infer_types=infer_types, mode=mode)

    def to_jsonl(self, path: str, encoding: str = 'utf-8') -> None:
        """Export one JSON document per line (streaming-friendly format)."""
        import json
        from .storage import UTinyDBEncoder
        with open(path, 'w', encoding=encoding) as f:
            for d in self._data:
                f.write(json.dumps(d, cls=UTinyDBEncoder, ensure_ascii=False))
                f.write('\n')

    def from_jsonl(self, path: str, encoding: str = 'utf-8',
                   mode: str = 'merge', preserve_id: bool = True) -> int:
        """Import JSONL rows. mode: 'merge' | 'upsert' | 'replace'."""
        import json
        from .storage import _decode_hook
        if mode not in ('merge', 'upsert', 'replace'):
            raise QueryError(f"invalid import mode: {mode!r}")
        rows = []
        with open(path, 'r', encoding=encoding) as f:
            for line_no, line in enumerate(f, 1):
                line = line.strip()
                if not line:
                    continue
                try:
                    doc = json.loads(line, object_hook=_decode_hook)
                except json.JSONDecodeError as e:
                    raise QueryError(f"invalid JSONL at line {line_no}: {e}") from e
                if not isinstance(doc, dict):
                    raise QueryError(f"JSONL line {line_no} is not an object")
                rows.append(doc)
        return self._import_rows(rows, mode=mode, preserve_id=preserve_id)

    def _import_rows(self, rows: list[dict], mode: str = 'merge',
                     preserve_id: bool = True) -> int:
        """Shared import logic for CSV/JSONL. Returns rows processed."""
        if mode == 'replace':
            self.clear()
        for doc in rows:
            doc = dict(doc)
            given_id = doc.get('_id')
            has_id = (isinstance(given_id, int) and not isinstance(given_id, bool)
                      and given_id >= 1)
            if mode == 'upsert' and has_id and any(
                d.get('_id') == given_id for d in self._data
            ):
                payload = {k: v for k, v in doc.items() if k != '_id'}
                self.update_by_id(given_id, payload)
                continue
            if mode == 'merge' and has_id and any(
                d.get('_id') == given_id for d in self._data
            ):
                continue  # keep existing document
            self.insert(doc, preserve_id=preserve_id)
        return len(rows)

    def from_list(self, data: list[dict]) -> list[dict]:
        return self.insert_many(data)

    def __repr__(self) -> str:
        return f"<Collection {self.name!r} docs={len(self._data)}>"


def _jsonish(v: Any) -> str:
    import json
    from .storage import UTinyDBEncoder
    try:
        return json.dumps(v, cls=UTinyDBEncoder, ensure_ascii=False)
    except (TypeError, ValueError):
        return repr(v)


# Avoid shadowing builtins
import builtins as _builtins
builtins_sum = _builtins.sum
builtins_min = _builtins.min
builtins_max = _builtins.max
