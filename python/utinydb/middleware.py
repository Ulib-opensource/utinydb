"""Storage middlewares.

Two kinds of middlewares exist:

* **Codecs** (:class:`Codec`) transform the serialized *content* of a
  JSONStorage file (compression, encryption).  They plug in via
  ``JSONStorage(codecs=[...])`` or ``UTinyDB(..., middlewares=[...])``.
* **Storage decorators** (:class:`Middleware`) wrap a whole backend and
  operate on the loaded *data* (caching).

All middlewares are optional and chainable::

    from utinydb import UTinyDB, CompressionMiddleware, CachingMiddleware

    db = UTinyDB('data.json', middlewares=[
        CompressionMiddleware(),          # codec: gzip the JSON text
        CachingMiddleware(),              # decorator: cache loaded data
    ])
"""

from __future__ import annotations

import copy
from typing import Any

from .errors import UTinyDBError
from .storage import StorageBase


# ── Codecs (content level) ──

class Codec:
    """Transforms serialized content on save / load."""

    def encode(self, content: str) -> str:
        raise NotImplementedError

    def decode(self, content: str) -> str:
        raise NotImplementedError


class CompressionMiddleware(Codec):
    """gzip-compress the JSON text (base64-wrapped so the file stays text).

    Files written without the codec still load: ``decode`` passes
    non-prefixed content through unchanged.
    """

    PREFIX = 'UTDBZ1:'

    def encode(self, content: str) -> str:
        import base64
        import gzip
        blob = gzip.compress(content.encode('utf-8'), compresslevel=6)
        return self.PREFIX + base64.b64encode(blob).decode('ascii')

    def decode(self, content: str) -> str:
        if not content.startswith(self.PREFIX):
            return content
        import base64
        import gzip
        blob = base64.b64decode(content[len(self.PREFIX):])
        return gzip.decompress(blob).decode('utf-8')


class EncryptionMiddleware(Codec):
    """Encrypt the JSON text with a passphrase (stdlib only).

    A SHA-256 based keystream XORs the content; the random nonce travels
    with the payload.  Files written without the codec load unchanged.

    Note: this provides confidentiality against casual file inspection;
    it is not a substitute for audited cryptography (e.g. AES-GCM).
    """

    PREFIX = 'UTDBE1:'

    def __init__(self, passphrase: str):
        if not passphrase:
            raise UTinyDBError("EncryptionMiddleware requires a passphrase")
        self.passphrase = passphrase

    def _keystream(self, nonce: bytes, length: int) -> bytes:
        import hashlib
        out = bytearray()
        counter = 0
        while len(out) < length:
            out += hashlib.sha256(
                self.passphrase.encode('utf-8') + nonce + counter.to_bytes(8, 'big')
            ).digest()
            counter += 1
        return bytes(out[:length])

    def encode(self, content: str) -> str:
        import base64
        import os
        raw = content.encode('utf-8')
        nonce = os.urandom(16)
        ks = self._keystream(nonce, len(raw))
        cipher = bytes(b ^ k for b, k in zip(raw, ks))
        return self.PREFIX + base64.b64encode(nonce + cipher).decode('ascii')

    def decode(self, content: str) -> str:
        if not content.startswith(self.PREFIX):
            return content
        import base64
        blob = base64.b64decode(content[len(self.PREFIX):])
        if len(blob) < 16:
            raise UTinyDBError("Encrypted payload too short")
        nonce, cipher = blob[:16], blob[16:]
        ks = self._keystream(nonce, len(cipher))
        raw = bytes(b ^ k for b, k in zip(cipher, ks))
        return raw.decode('utf-8')


# ── Storage decorators (data level) ──

class Middleware(StorageBase):
    """Base class for middlewares that wrap another storage backend."""

    def __init__(self, inner: StorageBase | None = None):
        self.inner = inner

    def _need(self) -> StorageBase:
        if self.inner is None:
            raise UTinyDBError(
                f"{type(self).__name__} is not bound to a storage backend"
            )
        return self.inner

    @property
    def path(self) -> str | None:  # type: ignore[override]
        return self._need().path if self.inner is not None else None

    @path.setter
    def path(self, value: str | None) -> None:
        if self.inner is not None:
            self.inner.path = value

    @property
    def pretty(self) -> bool:  # type: ignore[override]
        return self.inner.pretty if self.inner is not None else True

    @property
    def encoding(self) -> str:  # type: ignore[override]
        return self.inner.encoding if self.inner is not None else 'utf-8'

    def load(self) -> dict:
        return self._need().load()

    def save(self, data: dict, meta: dict | None = None) -> None:
        self._need().save(data, meta)

    def size(self) -> int:
        return self._need().size() if self.inner is not None else 0

    def exists(self) -> bool:
        return self._need().exists() if self.inner is not None else False

    def stamp(self) -> Any:
        return self._need().stamp() if self.inner is not None else None

    def current_stamp(self) -> Any:
        return self._need().current_stamp() if self.inner is not None else None


class CachingMiddleware(Middleware):
    """In-memory read cache with write-through invalidation.

    The first ``load()`` populates the cache; subsequent ``load()`` calls
    return a copy as long as the inner backend's freshness stamp is
    unchanged.  ``save()`` always writes through and refreshes the cache.
    """

    def __init__(self, inner: StorageBase | None = None):
        super().__init__(inner)
        self._cache: dict | None = None
        self._cached_stamp: Any = None

    def load(self) -> dict:
        inner = self._need()
        stamp = inner.stamp()
        if self._cache is not None and stamp == self._cached_stamp:
            return copy.deepcopy(self._cache)
        data = inner.load()
        self._cache = copy.deepcopy(data)
        self._cached_stamp = inner.stamp()
        return data

    def save(self, data: dict, meta: dict | None = None) -> None:
        inner = self._need()
        inner.save(data, meta)
        payload = copy.deepcopy(data)
        if meta is not None:
            payload['_meta'] = copy.deepcopy(meta)
        self._cache = payload
        self._cached_stamp = inner.stamp()

    def invalidate(self) -> None:
        """Drop the cached copy (forces a re-read on next load)."""
        self._cache = None
        self._cached_stamp = None


__all__ = [
    'Codec', 'CompressionMiddleware', 'EncryptionMiddleware',
    'Middleware', 'CachingMiddleware',
]
