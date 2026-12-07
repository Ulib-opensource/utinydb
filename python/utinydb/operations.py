"""Atomic update operations (ops)."""

from __future__ import annotations

from datetime import datetime
from typing import Any

from .paths import del_path, get_path, set_path


class Operation:
    """Base class for atomic operations."""

    #: field targeted by the operation (used for _id immutability checks)
    field: str | None = None

    def apply(self, doc: dict) -> dict:
        raise NotImplementedError


class Increment(Operation):
    def __init__(self, field: str, amount: int | float):
        self.field = field
        self.amount = amount

    def apply(self, doc: dict) -> dict:
        current = get_path(doc, self.field, 0)
        if current is None:
            current = 0
        set_path(doc, self.field, current + self.amount)
        return doc


class Decrement(Operation):
    def __init__(self, field: str, amount: int | float):
        self.field = field
        self.amount = amount

    def apply(self, doc: dict) -> dict:
        current = get_path(doc, self.field, 0)
        if current is None:
            current = 0
        set_path(doc, self.field, current - self.amount)
        return doc


class Set(Operation):
    """Set a field (dot paths supported) to a fixed value."""

    def __init__(self, field: str, value: Any):
        self.field = field
        self.value = value

    def apply(self, doc: dict) -> dict:
        set_path(doc, self.field, self.value)
        return doc


class Unset(Operation):
    """Remove a field (alias: remove_field)."""

    def __init__(self, field: str):
        self.field = field

    def apply(self, doc: dict) -> dict:
        if '.' in self.field:
            del_path(doc, self.field)
        else:
            doc.pop(self.field, None)
        return doc


class Push(Operation):
    def __init__(self, field: str, value: Any):
        self.field = field
        self.value = value

    def apply(self, doc: dict) -> dict:
        if get_path(doc, self.field, None) is None:
            set_path(doc, self.field, [])
        current = get_path(doc, self.field)
        if isinstance(current, list):
            current.append(self.value)
        return doc


class Pull(Operation):
    def __init__(self, field: str, value: Any):
        self.field = field
        self.value = value

    def apply(self, doc: dict) -> dict:
        current = get_path(doc, self.field, None)
        if isinstance(current, list):
            set_path(doc, self.field, [v for v in current if v != self.value])
        return doc


class AddToSet(Operation):
    """Append to a list only if the value is not already present."""

    def __init__(self, field: str, value: Any):
        self.field = field
        self.value = value

    def apply(self, doc: dict) -> dict:
        current = get_path(doc, self.field, None)
        if current is None:
            set_path(doc, self.field, [self.value])
        elif isinstance(current, list):
            if self.value not in current:
                current.append(self.value)
        return doc


class Min(Operation):
    """Set the field to ``value`` only if the current value is greater."""

    def __init__(self, field: str, value: Any):
        self.field = field
        self.value = value

    def apply(self, doc: dict) -> dict:
        current = get_path(doc, self.field, None)
        if current is None:
            set_path(doc, self.field, self.value)
        else:
            try:
                if self.value < current:
                    set_path(doc, self.field, self.value)
            except TypeError:
                pass
        return doc


class Max(Operation):
    """Set the field to ``value`` only if the current value is smaller."""

    def __init__(self, field: str, value: Any):
        self.field = field
        self.value = value

    def apply(self, doc: dict) -> dict:
        current = get_path(doc, self.field, None)
        if current is None:
            set_path(doc, self.field, self.value)
        else:
            try:
                if self.value > current:
                    set_path(doc, self.field, self.value)
            except TypeError:
                pass
        return doc


class Toggle(Operation):
    """Flip a boolean field (missing field is treated as False → True)."""

    def __init__(self, field: str):
        self.field = field

    def apply(self, doc: dict) -> dict:
        set_path(doc, self.field, not bool(get_path(doc, self.field, False)))
        return doc


class CurrentTimestamp(Operation):
    """Set the field to the current local datetime (isoformat on dump)."""

    def __init__(self, field: str):
        self.field = field

    def apply(self, doc: dict) -> dict:
        set_path(doc, self.field, datetime.now())
        return doc


class RemoveField(Operation):
    def __init__(self, field: str):
        self.field = field

    def apply(self, doc: dict) -> dict:
        if '.' in self.field:
            del_path(doc, self.field)
        else:
            doc.pop(self.field, None)
        return doc


class RenameField(Operation):
    def __init__(self, old_name: str, new_name: str):
        self.old_name = old_name
        self.new_name = new_name
        self.field = old_name

    def apply(self, doc: dict) -> dict:
        from .paths import _MISSING
        value = get_path(doc, self.old_name, _MISSING)
        if value is not _MISSING:
            del_path(doc, self.old_name)
            set_path(doc, self.new_name, value)
        return doc


# ── factory helpers ──

def increment(field: str, amount: int | float = 1) -> Increment:
    return Increment(field, amount)


def decrement(field: str, amount: int | float = 1) -> Decrement:
    return Decrement(field, amount)


def set(field: str, value: Any) -> Set:  # noqa: A001 - mirrors MongoDB $set
    return Set(field, value)


def unset(field: str) -> Unset:
    return Unset(field)


def push(field: str, value: Any) -> Push:
    return Push(field, value)


def pull(field: str, value: Any) -> Pull:
    return Pull(field, value)


def add_to_set(field: str, value: Any) -> AddToSet:
    return AddToSet(field, value)


def min(field: str, value: Any) -> Min:  # noqa: A001
    return Min(field, value)


def max(field: str, value: Any) -> Max:  # noqa: A001
    return Max(field, value)


def toggle(field: str) -> Toggle:
    return Toggle(field)


def current_timestamp(field: str) -> CurrentTimestamp:
    return CurrentTimestamp(field)


def remove_field(field: str) -> RemoveField:
    return RemoveField(field)


def rename_field(old_name: str, new_name: str) -> RenameField:
    return RenameField(old_name, new_name)


__all__ = [
    'Operation', 'Increment', 'Decrement', 'Set', 'Unset', 'Push', 'Pull',
    'AddToSet', 'Min', 'Max', 'Toggle', 'CurrentTimestamp', 'RemoveField',
    'RenameField', 'increment', 'decrement', 'set', 'unset', 'push', 'pull',
    'add_to_set', 'min', 'max', 'toggle', 'current_timestamp',
    'remove_field', 'rename_field',
]
