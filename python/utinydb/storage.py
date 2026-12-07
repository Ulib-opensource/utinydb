"""Pluggable storage backends with atomic writes and special type support.

Backends implement the :class:`StorageBase` interface (``load`` / ``save``).
``JSONStorage`` is the default file backend; ``MemoryStorage`` keeps data in
RAM.  Content codecs (compression, encryption) plug into ``JSONStorage`` and
storage middlewares (caching) wrap any backend — see ``middleware.py``.

File format (written by JSONStorage)::

    {
      "_meta": {"version": 1, "indexes": {"users": [...]}},
      "users": [ {"_id": 1, ...}, ... ],
      ...
    }

Writes are atomic: data is written to a temporary file in the same
directory, flushed + fsync'd, then renamed over the target.  A crash during
save can never leave a truncated JSON file.
"""

from __future__ import annotations

import copy
import json
import os
import tempfile
from abc import ABC, abstractmethod
from base64 import b64decode, b64encode
from datetime import date, datetime, time
from decimal import Decimal
from typing import Any

from .errors import SerializationError, StorageError


# ── Special type encoding ──

class UTinyDBEncoder(json.JSONEncoder):
    """JSON encoder with support for special Python types."""

    def default(self, obj: Any) -> Any:
        if isinstance(obj, datetime):
            return {'$datetime': obj.isoformat()}
        if isinstance(obj, date):
            return {'$date': obj.isoformat()}
        if isinstance(obj, time):
            return {'$time': obj.isoformat()}
        if isinstance(obj, bytes):
            return {'$bytes': b64encode(obj).decode('ascii')}
        if isinstance(obj, set):
            return {'$set': sorted(obj, key=str)}
        if isinstance(obj, Decimal):
            return {'$decimal': str(obj)}
        return super().default(obj)


def _decode_hook(obj: dict) -> Any:
    if len(obj) == 1:
        if '$datetime' in obj:
            return datetime.fromisoformat(obj['$datetime'])
        if '$date' in obj:
            return date.fromisoformat(obj['$date'])
        if '$time' in obj:
            return time.fromisoformat(obj['$time'])
        if '$bytes' in obj:
            return b64decode(obj['$bytes'])
        if '$set' in obj:
            return set(obj['$set'])
        if '$decimal' in obj:
            return Decimal(obj['$decimal'])
    return obj


# ── Backend interface ──

class StorageBase(ABC):
    """Interface every storage backend must implement."""

    path: str | None = None
    pretty: bool = True
    encoding: str = 'utf-8'

    @abstractmethod
    def load(self) -> dict:
        """Return the raw payload (tables + ``_meta``). Missing file → {}."""

    @abstractmethod
    def save(self, data: dict, meta: dict | None = None) -> None:
        """Persist ``data`` (and ``meta`` under the ``_meta`` key)."""

    def size(self) -> int:
        """Size of the backing store in bytes (0 if none)."""
        return 0

    def exists(self) -> bool:
        """True when the backing store already holds data on disk."""
        return False

    def stamp(self) -> Any:
        """Opaque freshness stamp used by caching middlewares."""
        return None

    def current_stamp(self) -> Any:
        """Stamp of the backing store as it is *right now* (None if unknown)."""
        return None


class JSONStorage(StorageBase):
    """JSON file backend with atomic writes, backup and optional codecs."""

    def __init__(self, path: str | None = None, pretty: bool = True,
                 backup: bool = False, encoding: str = 'utf-8',
                 codecs: list | None = None):
        self.path = path
        self.pretty = pretty
        self.backup = backup
        self.encoding = encoding
        self.codecs: list = list(codecs or [])
        self._stamp: tuple | None = None

    # -- freshness stamp (mtime_ns, size) --

    def stamp(self) -> tuple | None:
        return self._stamp

    def _current_stat(self) -> tuple | None:
        if not self.path or not os.path.exists(self.path):
            return None
        st = os.stat(self.path)
        return (st.st_mtime_ns, st.st_size)

    def current_stamp(self) -> tuple | None:
        return self._current_stat()

    def _remember_stat(self) -> None:
        self._stamp = self._current_stat()

    # -- load --

    def load(self) -> dict:
        if self.path is None:
            return {}
        if not os.path.exists(self.path):
            self._stamp = None
            return {}
        try:
            with open(self.path, 'r', encoding=self.encoding) as f:
                content = f.read()
        except PermissionError as e:
            raise StorageError(f"Cannot read {self.path}: Permission denied") from e
        except OSError as e:
            raise StorageError(f"Cannot read {self.path}: {e}") from e

        content = content.strip()
        if not content:
            self._remember_stat()
            return {}
        # Codecs were applied in order on save → decode in reverse order.
        for codec in reversed(self.codecs):
            try:
                content = codec.decode(content)
            except Exception as e:
                raise SerializationError(
                    f"Cannot decode {self.path} with {type(codec).__name__}: {e}"
                ) from e
        try:
            data = json.loads(content, object_hook=_decode_hook)
        except json.JSONDecodeError as e:
            raise SerializationError(f"Invalid JSON in {self.path}: {e}") from e
        if not isinstance(data, dict):
            raise SerializationError(
                f"Invalid file format in {self.path}: root must be an object"
            )
        self._remember_stat()
        return data

    # -- save --

    def save(self, data: dict, meta: dict | None = None) -> None:
        if self.path is None:
            return
        payload = dict(data)
        if meta is not None:
            payload['_meta'] = copy.deepcopy(meta)

        indent = 2 if self.pretty else None
        try:
            content = json.dumps(payload, cls=UTinyDBEncoder, indent=indent,
                                 ensure_ascii=False)
        except (TypeError, ValueError) as e:
            raise SerializationError(f"Cannot serialize database: {e}") from e

        for codec in self.codecs:
            content = codec.encode(content)

        if self.backup and os.path.exists(self.path):
            backup_path = self.path + '.bak'
            try:
                with open(self.path, 'r', encoding=self.encoding) as src:
                    with open(backup_path, 'w', encoding=self.encoding) as dst:
                        dst.write(src.read())
            except OSError as e:
                raise StorageError(f"Cannot write backup {backup_path}: {e}") from e

        dir_name = os.path.dirname(os.path.abspath(self.path))
        try:
            fd, tmp_path = tempfile.mkstemp(dir=dir_name, suffix='.tmp')
        except OSError as e:
            raise StorageError(f"Cannot create temp file in {dir_name}: {e}") from e
        try:
            with os.fdopen(fd, 'w', encoding=self.encoding) as f:
                f.write(content)
                f.flush()
                os.fsync(f.fileno())
            os.replace(tmp_path, self.path)
            self._fsync_dir(dir_name)
        except OSError as e:
            try:
                os.unlink(tmp_path)
            except OSError:
                pass
            raise StorageError(f"Cannot write {self.path}: {e}") from e
        except Exception:
            try:
                os.unlink(tmp_path)
            except OSError:
                pass
            raise
        self._remember_stat()

    @staticmethod
    def _fsync_dir(dir_name: str) -> None:
        """Best-effort directory fsync so the rename itself is durable (POSIX)."""
        if os.name == 'posix':
            try:
                dfd = os.open(dir_name, os.O_RDONLY)
                try:
                    os.fsync(dfd)
                finally:
                    os.close(dfd)
            except OSError:
                pass

    def size(self) -> int:
        if self.path and os.path.exists(self.path):
            return os.path.getsize(self.path)
        return 0

    def exists(self) -> bool:
        return bool(self.path and os.path.exists(self.path))


class MemoryStorage(StorageBase):
    """In-memory backend — data is lost when the instance is dropped."""

    def __init__(self) -> None:
        self._data: dict = {}
        self._rev = 0

    def stamp(self) -> int:
        return self._rev

    def load(self) -> dict:
        return copy.deepcopy(self._data)

    def save(self, data: dict, meta: dict | None = None) -> None:
        payload = copy.deepcopy(data)
        if meta is not None:
            payload['_meta'] = copy.deepcopy(meta)
        self._data = payload
        self._rev += 1

    def exists(self) -> bool:
        return bool(self._data)


# Backward-compatible name (historical public API).
Storage = JSONStorage

__all__ = [
    'StorageBase', 'JSONStorage', 'MemoryStorage', 'Storage',
    'UTinyDBEncoder', '_decode_hook',
]
