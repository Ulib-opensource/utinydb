"""Dot-path helpers for nested documents.

A "path" is a dotted string such as ``"address.city"`` or ``"tags.0"``.
These helpers are used by projection, updates, operations and SQL UPDATE
so nested documents behave consistently everywhere.
"""

from __future__ import annotations

from typing import Any

# Single shared sentinel — must be the SAME object as query._MISSING so
# results of _resolve() compare correctly against get_path() defaults.
from .query import _MISSING


def split_path(path: str) -> list[str]:
    return path.split('.')


def get_path(doc: Any, path: str, default: Any = _MISSING) -> Any:
    """Resolve a dotted path. Returns ``default`` (missing) if absent."""
    cur = doc
    for part in split_path(path):
        if isinstance(cur, dict) and part in cur:
            cur = cur[part]
        elif isinstance(cur, list) and part.isdigit() and int(part) < len(cur):
            cur = cur[int(part)]
        else:
            return default
    return cur


def set_path(doc: dict, path: str, value: Any, create: bool = True) -> bool:
    """Set ``value`` at a dotted path, creating intermediate dicts.

    Returns True if the value was set. With ``create=False`` the path is
    only set when every intermediate node already exists.
    """
    parts = split_path(path)
    if not parts:
        return False
    cur: Any = doc
    for i, part in enumerate(parts[:-1]):
        if isinstance(cur, dict):
            if part not in cur:
                if not create:
                    return False
                cur[part] = {}
            nxt = cur[part]
            if not isinstance(nxt, dict):
                if not create:
                    return False
                nxt = {}
                cur[part] = nxt
            cur = nxt
        elif isinstance(cur, list) and part.isdigit() and int(part) < len(cur):
            cur = cur[int(part)]
        else:
            return False
    if isinstance(cur, dict):
        cur[parts[-1]] = value
        return True
    if isinstance(cur, list) and parts[-1].isdigit() and int(parts[-1]) < len(cur):
        cur[int(parts[-1])] = value
        return True
    return False


def del_path(doc: dict, path: str) -> bool:
    """Remove the value at a dotted path. Returns True if removed."""
    parts = split_path(path)
    if not parts:
        return False
    cur: Any = doc
    for part in parts[:-1]:
        if isinstance(cur, dict) and part in cur:
            cur = cur[part]
        elif isinstance(cur, list) and part.isdigit() and int(part) < len(cur):
            cur = cur[int(part)]
        else:
            return False
    if isinstance(cur, dict):
        return cur.pop(parts[-1], _MISSING) is not _MISSING
    if isinstance(cur, list) and parts[-1].isdigit() and int(parts[-1]) < len(cur):
        cur.pop(int(parts[-1]))
        return True
    return False


def has_path(doc: Any, path: str) -> bool:
    return get_path(doc, path) is not _MISSING


__all__ = ['split_path', 'get_path', 'set_path', 'del_path', 'has_path', '_MISSING']
