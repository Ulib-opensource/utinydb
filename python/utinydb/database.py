"""Main UTinyDB class."""

from __future__ import annotations

import copy
import json
import threading
from typing import Any, Callable, ClassVar

from .cache import QueryCache
from .collection import Collection
from .errors import (
    QueryError,
    SerializationError,
    SQLError,
    StorageError,
    UTinyDBError,
)
from .lockfile import FileLock
from .middleware import Codec, Middleware
from .sql.executor import SQLExecutor
from .sql.parser import (
    DeleteStmt,
    InsertStmt,
    SelectStmt,
    UpdateStmt,
    parse_sql,
)
from .storage import JSONStorage, MemoryStorage, Storage, StorageBase

# Re-exported for backward compatibility (``from utinydb.database import UTinyDBError``).
__all__ = ['UTinyDB', 'UTinyDBError']

DEFAULT_TABLE = '_default'
RESERVED_TABLES = {'_meta'}
DEFAULT_META: dict = {'version': 1, 'indexes': {}}


class UTinyDB:
    """Universal TinyDB — JSON file database with SQL support.

    Args:
        path: JSON file path (None → in-memory, or pass ``storage=``).
        storage: pluggable backend (``JSONStorage``, ``MemoryStorage``,
            a middleware chain, ...). Overrides ``path``.
        middlewares: list of :class:`Codec` (compression/encryption) and/or
            unbound :class:`Middleware` decorators (caching).
        pretty: pretty-print the JSON file.
        auto_save: persist after every mutation (default True).
        backup: keep a ``.bak`` copy before each save.
        encoding: file encoding.
        file_lock: take an exclusive inter-process lock on open (default False;
            without it UTinyDB is NOT multi-process safe).
        query_cache: enable the dict-condition result cache.
        cache_size: max number of cached query results.
        max_query_rows: abort SQL statements that would examine more rows
            (None = unlimited).
        auto_migrate: on open, apply registered migrations when the file
            version is older than ``FORMAT_VERSION``.
    """

    #: File format version written by this build.
    FORMAT_VERSION: ClassVar[int] = 1
    #: Registered migrations: from_version -> (to_version, fn(data) -> data|None)
    _migrations: ClassVar[dict[int, tuple[int, Callable]]] = {}

    def __init__(self, path: str | None = None, *,
                 storage: StorageBase | None = None,
                 middlewares: list | None = None,
                 pretty: bool = True,
                 auto_save: bool = True,
                 backup: bool = False,
                 encoding: str = 'utf-8',
                 file_lock: bool = False,
                 query_cache: bool = False,
                 cache_size: int = 128,
                 max_query_rows: int | None = None,
                 auto_migrate: bool = False):
        middlewares = list(middlewares or [])
        codecs = [m for m in middlewares if isinstance(m, Codec)]
        wrappers = [m for m in middlewares if isinstance(m, Middleware)]

        if storage is None:
            storage = JSONStorage(path, pretty=pretty, backup=backup,
                                  encoding=encoding, codecs=codecs)
        else:
            if codecs:
                if isinstance(storage, JSONStorage):
                    storage.codecs.extend(codecs)
                else:
                    raise UTinyDBError(
                        "content codecs (compression/encryption) require a "
                        "JSONStorage backend"
                    )
        for w in wrappers:
            if w.inner is None:
                w.inner = storage
            storage = w

        self._storage = storage
        self._auto_save_enabled = auto_save
        self._max_query_rows = max_query_rows
        self._lock = threading.RLock()
        self._tx_depth = 0
        self._active_tx: Any = None
        self._collections: dict[str, Collection] = {}
        self._meta: dict = copy.deepcopy(DEFAULT_META)
        self._data: dict[str, list[dict]] = {}
        self._query_cache: QueryCache | None = (
            QueryCache(cache_size) if query_cache else None
        )
        self._file_lock: FileLock | None = None

        # Optional inter-process lock — taken before reading the file.
        if file_lock and getattr(storage, 'path', None):
            self._file_lock = FileLock(storage.path)
            try:
                self._file_lock.acquire()
            except StorageError:
                self._file_lock = None
                raise

        try:
            raw = self._storage.load()
            self._ingest(raw)
        except (json.JSONDecodeError, PermissionError) as e:
            self._release_lock()
            raise UTinyDBError(f"Cannot open {path}: {e}") from e
        except Exception:
            self._release_lock()
            raise

        if auto_migrate and self.version < type(self).FORMAT_VERSION:
            try:
                self.migrate()
            except Exception:
                self._release_lock()
                raise

        self._sql_executor = SQLExecutor(self)

    # ── Context manager ──

    def __enter__(self) -> UTinyDB:
        return self

    def __exit__(self, *args: Any) -> None:
        self.close()

    def close(self) -> None:
        try:
            self._save()
        finally:
            self._release_lock()

    def _release_lock(self) -> None:
        if self._file_lock is not None:
            self._file_lock.release()
            self._file_lock = None

    # ── File ingest / validation ──

    def _ingest(self, raw: Any) -> None:
        """Validate a raw payload and split it into ``_meta`` + tables."""
        if not isinstance(raw, dict):
            raise SerializationError("File format error: root must be an object")

        meta_raw = raw.pop('_meta', None)
        if meta_raw is not None and not isinstance(meta_raw, dict):
            raise SerializationError("File format error: '_meta' must be an object")
        meta = copy.deepcopy(DEFAULT_META)
        if meta_raw:
            meta.update(meta_raw)
        version = meta.get('version', 1)
        if not isinstance(version, int) or isinstance(version, bool) or version < 1:
            raise SerializationError(f"File format error: bad version {version!r}")
        if version > type(self).FORMAT_VERSION:
            raise SerializationError(
                f"File format v{version} is newer than supported "
                f"v{type(self).FORMAT_VERSION}"
            )
        if not isinstance(meta.get('indexes', {}), dict):
            raise SerializationError("File format error: '_meta.indexes' must be an object")

        tables: dict[str, list[dict]] = {}
        for name, docs in raw.items():
            if name in RESERVED_TABLES:
                raise SerializationError(f"Reserved table name: '{name}'")
            if not isinstance(docs, list):
                raise SerializationError(
                    f"Table '{name}' must be a list, got {type(docs).__name__}"
                )
            for i, doc in enumerate(docs):
                if not isinstance(doc, dict):
                    raise SerializationError(
                        f"Document #{i} in '{name}' must be an object"
                    )
            tables[name] = docs

        self._validate_ids(tables)
        self._meta = meta
        self._data = tables
        self._collections.clear()

        # Eagerly restore declared indexes so unique violations in a
        # hand-edited file are detected at open/reload time (TDL #14).
        for name in list(meta.get('indexes', {})):
            if name in tables:
                Collection(name, tables[name], self)

    @staticmethod
    def _validate_ids(tables: dict[str, list[dict]]) -> None:
        """Enforce the _id policy: positive int, unique; repair missing ids."""
        for name, docs in tables.items():
            seen: set[int] = set()
            max_id = 0
            for i, doc in enumerate(docs):
                if '_id' not in doc:
                    continue
                doc_id = doc['_id']
                if (not isinstance(doc_id, int) or isinstance(doc_id, bool)
                        or doc_id < 1):
                    raise SerializationError(
                        f"Table '{name}' document #{i}: _id must be a positive "
                        f"integer, got {doc_id!r}"
                    )
                if doc_id in seen:
                    raise SerializationError(
                        f"Table '{name}': duplicate _id {doc_id} "
                        "(file edited by hand?)"
                    )
                seen.add(doc_id)
                if doc_id > max_id:
                    max_id = doc_id
            # Repair documents missing an _id (documented auto-repair).
            next_id = max_id + 1
            for doc in docs:
                if '_id' not in doc:
                    doc['_id'] = next_id
                    seen.add(next_id)
                    next_id += 1

    # ── Migrations ──

    @classmethod
    def migration(cls, from_version: int, to_version: int):
        """Decorator registering a format migration::

            @UTinyDB.migration(1, 2)
            def _v2(data):
                ...
        """
        def decorator(fn: Callable) -> Callable:
            if from_version in cls._migrations:
                raise UTinyDBError(
                    f"migration from v{from_version} already registered"
                )
            cls._migrations[from_version] = (to_version, fn)
            return fn
        return decorator

    @property
    def version(self) -> int:
        """Current file format version of this database."""
        return int(self._meta.get('version', 1))

    def migrate(self, target: int | None = None,
                fn: Callable[[dict], dict | None] | None = None) -> int:
        """Upgrade the data to ``target`` version.

        * ``migrate(target, fn)`` — one-shot: ``fn(data)`` transforms the
          tables in place (or returns a new dict).
        * ``migrate(target)`` — applies the chain of migrations registered
          with ``@UTinyDB.migration(from, to)``.
        * ``migrate()`` — targets ``FORMAT_VERSION``.
        """
        with self._lock:
            current = self.version
            if target is None:
                target = type(self).FORMAT_VERSION
            if target < current:
                raise UTinyDBError(
                    f"cannot migrate downwards (v{current} -> v{target})"
                )
            if target == current:
                return current

            if fn is not None:
                result = fn(self._data)
                if result is not None:
                    self._data = result
                self._meta['version'] = target
            else:
                while current < target:
                    step = self._migrations.get(current)
                    if step is None:
                        raise UTinyDBError(
                            f"no migration registered from v{current} "
                            f"(target v{target})"
                        )
                    nxt, migrate_fn = step
                    if nxt <= current or nxt > target:
                        raise UTinyDBError(
                            f"bad migration step v{current} -> v{nxt} "
                            f"for target v{target}"
                        )
                    result = migrate_fn(self._data)
                    if result is not None:
                        self._data = result
                    current = nxt
                    self._meta['version'] = current

            self._validate_ids(self._data)
            self._collections.clear()
            self._query_cache_clear()
            self._auto_save()
            return self.version

    # ── Collection access ──

    def collection(self, name: str) -> Collection:
        if not isinstance(name, str) or not name:
            raise QueryError("collection name must be a non-empty string")
        if name in RESERVED_TABLES:
            raise QueryError(f"'{name}' is a reserved collection name")
        with self._lock:
            if name not in self._data:
                self._data[name] = []
            if name not in self._collections:
                self._collections[name] = Collection(name, self._data[name], self)
            return self._collections[name]

    def table(self, name: str) -> Collection:
        """TinyDB-compatible alias of :meth:`collection` (``db.table('users')``)."""
        return self.collection(name)

    def __getitem__(self, name: str) -> Collection:
        return self.collection(name)

    def collections(self) -> list[str]:
        return list(self._data.keys())

    def tables(self) -> list[str]:
        """TinyDB-compatible alias of :meth:`collections`."""
        return self.collections()

    def drop(self, name: str) -> bool:
        """Drop a collection. Returns True if it existed (TinyDB: db.drop)."""
        with self._lock:
            existed = name in self._data
            self._data.pop(name, None)
            self._collections.pop(name, None)
            self._meta.get('indexes', {}).pop(name, None)
            self._invalidate_cache(name)
            if existed:
                self._auto_save()
            return existed

    # ── TinyDB-compatible default-table API ──

    def _default(self) -> Collection:
        return self.collection(DEFAULT_TABLE)

    def insert(self, doc: dict) -> dict:
        """Insert into the default table (TinyDB ``db.insert``)."""
        return self._default().insert(doc)

    def insert_many(self, docs: list[dict]) -> list[dict]:
        return self._default().insert_many(docs)

    def all(self) -> list[dict]:
        """All documents of the default table (TinyDB ``db.all``)."""
        return self._default().all()

    def search(self, condition: dict | Query) -> list[dict]:
        """Search the default table (TinyDB ``db.search``)."""
        return self._default().search(condition)

    def get(self, doc_id: int) -> dict | None:
        """Fetch by doc_id (== ``_id``) from the default table."""
        return self._default().get(doc_id)

    def count(self, condition: dict | Query | None = None) -> int:
        return self._default().count(condition)

    def remove(self, condition: dict | Query) -> int:
        """Remove from the default table (TinyDB ``db.remove``)."""
        return self._default().remove(condition)

    def truncate(self) -> None:
        """Clear the default table (TinyDB ``db.truncate``)."""
        self._default().truncate()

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

    def explain(self, query: str, *args: Any, **kwargs: Any) -> list[dict]:
        """Return the execution plan for a SQL statement (no execution)."""
        with self._lock:
            stmt = parse_sql(query)
            return self._sql_executor.explain(stmt, args, kwargs)

    # ── Query cache ──

    @property
    def query_cache(self) -> QueryCache | None:
        return self._query_cache

    def enable_query_cache(self, cache_size: int | None = None) -> QueryCache:
        if self._query_cache is None:
            self._query_cache = QueryCache(cache_size or 128)
        else:
            self._query_cache.enabled = True
        return self._query_cache

    def disable_query_cache(self) -> None:
        if self._query_cache is not None:
            self._query_cache.enabled = False

    def _query_cache_clear(self) -> None:
        if self._query_cache is not None:
            self._query_cache.clear()

    def _invalidate_cache(self, collection: str | None = None) -> None:
        if self._query_cache is not None:
            self._query_cache.invalidate(collection)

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
            self._storage.save(self._data, self._meta)

    def _auto_save(self) -> None:
        if self._auto_save_enabled:
            self._save()

    def reload(self) -> None:
        """Re-read the file from disk (picks up external modifications)."""
        with self._lock:
            raw = self._storage.load()
            self._ingest(raw)
            self._query_cache_clear()

    def changed_externally(self) -> bool:
        """True when the file on disk differs from what we last read/written."""
        current = self._storage.current_stamp()
        if current is None:
            return False
        return current != self._storage.stamp()

    def export_to(self, path: str) -> None:
        s = JSONStorage(path=path, pretty=self._storage.pretty,
                        encoding=self._storage.encoding)
        s.save(copy.deepcopy(self._data), copy.deepcopy(self._meta))

    def import_from(self, path: str, replace: bool = False,
                    mode: str | None = None) -> None:
        """Import another UTinyDB JSON file.

        mode: ``'merge'`` (default; skip documents whose _id already exists),
        ``'upsert'`` (update existing by _id) or ``'replace'`` (clear first).
        ``replace=True`` is shorthand for ``mode='replace'``.
        The incoming file's ``_meta`` is ignored (indexes/version stay local).
        """
        if mode is None:
            mode = 'replace' if replace else 'merge'
        if mode not in ('merge', 'upsert', 'replace'):
            raise QueryError(f"invalid import mode: {mode!r}")
        s = JSONStorage(path=path, encoding=self._storage.encoding)
        other = s.load()
        other.pop('_meta', None)
        with self._lock:
            if mode == 'replace':
                self._data.clear()
                self._collections.clear()
                self._meta['indexes'] = {}
                self._query_cache_clear()
            for name, docs in other.items():
                if name in RESERVED_TABLES:
                    continue
                if not isinstance(docs, list):
                    raise SerializationError(
                        f"Import error: table '{name}' must be a list"
                    )
                col = self.collection(name)
                row_mode = 'upsert' if mode == 'upsert' else 'merge'
                col._import_rows([dict(d) for d in docs if isinstance(d, dict)],
                                 mode=row_mode, preserve_id=True)
            self._auto_save()

    def dumps(self) -> str:
        """Serialize the whole database (tables + _meta) to a JSON string."""
        payload = dict(self._data)
        payload['_meta'] = self._meta
        from .storage import UTinyDBEncoder
        return json.dumps(payload, cls=UTinyDBEncoder, ensure_ascii=False,
                          indent=2 if self._storage.pretty else None)

    def loads(self, content: str) -> None:
        """Replace the database content from a JSON string (see dumps)."""
        from .storage import _decode_hook
        try:
            raw = json.loads(content, object_hook=_decode_hook)
        except json.JSONDecodeError as e:
            raise SerializationError(f"Invalid JSON: {e}") from e
        with self._lock:
            self._ingest(raw)
            self._collections.clear()
            self._query_cache_clear()
            self._auto_save()

    def size(self) -> int:
        return self._storage.size()


# Late import to avoid a circular alias at module load (Query used in signatures).
from .query import Query  # noqa: E402
