"""Atomic update operations (ops)."""

from __future__ import annotations

from typing import Any


class Operation:
    """Base class for atomic operations."""

    def apply(self, doc: dict) -> dict:
        raise NotImplementedError


class Increment(Operation):
    def __init__(self, field: str, amount: int | float):
        self.field = field
        self.amount = amount

    def apply(self, doc: dict) -> dict:
        doc[self.field] = doc.get(self.field, 0) + self.amount
        return doc


class Decrement(Operation):
    def __init__(self, field: str, amount: int | float):
        self.field = field
        self.amount = amount

    def apply(self, doc: dict) -> dict:
        doc[self.field] = doc.get(self.field, 0) - self.amount
        return doc


class Push(Operation):
    def __init__(self, field: str, value: Any):
        self.field = field
        self.value = value

    def apply(self, doc: dict) -> dict:
        if self.field not in doc:
            doc[self.field] = []
        doc[self.field].append(self.value)
        return doc


class Pull(Operation):
    def __init__(self, field: str, value: Any):
        self.field = field
        self.value = value

    def apply(self, doc: dict) -> dict:
        if self.field in doc and isinstance(doc[self.field], list):
            doc[self.field] = [v for v in doc[self.field] if v != self.value]
        return doc


class RemoveField(Operation):
    def __init__(self, field: str):
        self.field = field

    def apply(self, doc: dict) -> dict:
        doc.pop(self.field, None)
        return doc


class RenameField(Operation):
    def __init__(self, old_name: str, new_name: str):
        self.old_name = old_name
        self.new_name = new_name

    def apply(self, doc: dict) -> dict:
        if self.old_name in doc:
            doc[self.new_name] = doc.pop(self.old_name)
        return doc


def increment(field: str, amount: int | float = 1) -> Increment:
    return Increment(field, amount)


def decrement(field: str, amount: int | float = 1) -> Decrement:
    return Decrement(field, amount)


def push(field: str, value: Any) -> Push:
    return Push(field, value)


def pull(field: str, value: Any) -> Pull:
    return Pull(field, value)


def remove_field(field: str) -> RemoveField:
    return RemoveField(field)


def rename_field(old_name: str, new_name: str) -> RenameField:
    return RenameField(old_name, new_name)
