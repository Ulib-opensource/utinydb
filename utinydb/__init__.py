"""UTinyDB — Universal TinyDB with SQL support."""

from .database import UTinyDB, UTinyDBError
from .query import where
from . import operations as ops
from .sql.parser import SQLError
from .index import UniqueError

__all__ = ['UTinyDB', 'UTinyDBError', 'where', 'ops', 'SQLError', 'UniqueError']
__version__ = '1.0.0'
