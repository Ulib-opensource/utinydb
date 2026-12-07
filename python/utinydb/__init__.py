"""UTinyDB — Universal TinyDB with SQL support."""

from .database import UTinyDB, DEFAULT_TABLE
from .errors import (
    ConstraintError,
    QueryError,
    SerializationError,
    SQLError,
    StorageError,
    TransactionError,
    UniqueError,
    UTinyDBError,
)
from .middleware import (
    CachingMiddleware,
    Codec,
    CompressionMiddleware,
    EncryptionMiddleware,
    Middleware,
)
from .query import Query, where
from . import operations as ops
from .storage import JSONStorage, MemoryStorage, Storage, StorageBase

__all__ = [
    'UTinyDB', 'UTinyDBError', 'QueryError', 'SQLError', 'TransactionError',
    'ConstraintError', 'UniqueError', 'StorageError', 'SerializationError',
    'Query', 'where', 'ops',
    'JSONStorage', 'MemoryStorage', 'Storage', 'StorageBase',
    'Codec', 'Middleware', 'CachingMiddleware', 'CompressionMiddleware',
    'EncryptionMiddleware',
    'DEFAULT_TABLE',
]
__version__ = '1.1.0'
