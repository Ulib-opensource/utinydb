"""Typed error hierarchy for UTinyDB.

All library errors derive from UTinyDBError so callers can catch a single
base class, while still being able to distinguish failure modes::

    UTinyDBError
    ├── QueryError          fluent/dict query misuse, immutable _id, ...
    ├── SQLError            SQL parse or execution error
    ├── TransactionError    commit/rollback failure
    ├── ConstraintError     schema / FK / unique violations
    │   └── UniqueError     duplicate value on a unique index
    ├── StorageError        I/O, locking, backing store failure
    └── SerializationError  malformed JSON, invalid file format, bad _id
"""

from __future__ import annotations


class UTinyDBError(Exception):
    """Base class for every UTinyDB error."""


class QueryError(UTinyDBError):
    """Invalid query or invalid mutation request (e.g. modifying _id)."""


class SQLError(UTinyDBError):
    """SQL parsing or execution failure."""


class TransactionError(UTinyDBError):
    """Transaction could not be committed or rolled back."""


class ConstraintError(UTinyDBError):
    """A declared constraint (schema, foreign key, unique) was violated."""


class UniqueError(ConstraintError):
    """Duplicate value on a unique index."""


class StorageError(UTinyDBError):
    """The backing store could not be read, written or locked."""


class SerializationError(UTinyDBError):
    """The stored payload is malformed or violates the file format."""


__all__ = [
    'UTinyDBError', 'QueryError', 'SQLError', 'TransactionError',
    'ConstraintError', 'UniqueError', 'StorageError', 'SerializationError',
]
