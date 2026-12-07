"""Optional document schema and light foreign keys.

A schema is declared per collection and validated on insert / update /
upsert.  It is a session-level feature: schemas are *not* persisted in the
file format (reopening a database requires re-declaring them).

Spec format::

    users.schema({
        'email': str,                          # type only
        'age': int,                            # type only
        'role': {'in': ['admin', 'user']},     # allowed values
        'name': {'type': str, 'required': True},
        'plan': {'type': str, 'default': 'free'},
        'age2': {'type': int, 'check': lambda v: 0 <= v <= 150},
    })

Rules:

* ``required`` — missing/None value rejected (default False).
* ``default``  — applied on insert when the field is absent (not on update).
* ``type``     — value must be an instance of the given type(s).
                 ``bool`` is *not* accepted for ``int`` fields (documented
                 strictness) but ``int`` is accepted for ``float`` fields.
* ``in``       — value must be one of the listed values.
* ``check``    — arbitrary callable, must return True.

Foreign keys are validated on insert/update only (no cascade, no
referential repair on delete — documented as "light FK")::

    users.foreign_key('team_id', 'teams')            # refs teams._id
    users.foreign_key('team', 'teams', 'code')       # refs teams.code
"""

from __future__ import annotations

from typing import Any, Callable

from .errors import ConstraintError, QueryError


def _type_name(t: Any) -> str:
    if isinstance(t, tuple):
        return '/'.join(getattr(x, '__name__', str(x)) for x in t)
    return getattr(t, '__name__', str(t))


def _check_type(value: Any, expected: Any) -> bool:
    types = expected if isinstance(expected, tuple) else (expected,)
    for t in types:
        if t is int:
            # bool is a subclass of int — reject it for int fields.
            if isinstance(value, bool):
                continue
            if isinstance(value, int):
                return True
        elif t is float:
            if isinstance(value, bool):
                continue
            if isinstance(value, (int, float)):
                return True
        elif isinstance(value, t):
            return True
    return False


class FieldRule:
    """Compiled rule for one field."""

    def __init__(self, spec: Any):
        if isinstance(spec, dict):
            self.type = spec.get('type')
            self.required = bool(spec.get('required', False))
            self.default = spec.get('default', _NO_DEFAULT)
            self.allowed = spec.get('in')
            self.check = spec.get('check')
        else:
            self.type = spec
            self.required = False
            self.default = _NO_DEFAULT
            self.allowed = None
            self.check = None
        if self.default is not _NO_DEFAULT and self.type is not None:
            if not _check_type(self.default, self.type):
                raise QueryError(
                    f"default {self.default!r} does not match type {_type_name(self.type)}"
                )

    def validate_insert(self, field: str, doc: dict) -> None:
        if field not in doc or doc[field] is None:
            if self.default is not _NO_DEFAULT:
                doc[field] = self.default
            elif self.required:
                raise ConstraintError(f"missing required field '{field}'")
            else:
                return
        self._validate_value(field, doc[field])

    def validate_update(self, field: str, doc: dict) -> None:
        if field not in doc:
            return
        if doc[field] is None and not self.required:
            return
        self._validate_value(field, doc[field])

    def _validate_value(self, field: str, value: Any) -> None:
        if value is None:
            if self.required:
                raise ConstraintError(f"field '{field}' cannot be None")
            return
        if self.type is not None and not _check_type(value, self.type):
            raise ConstraintError(
                f"field '{field}' expects {_type_name(self.type)}, "
                f"got {type(value).__name__}"
            )
        if self.allowed is not None and value not in self.allowed:
            raise ConstraintError(
                f"field '{field}' value {value!r} not in allowed list {self.allowed!r}"
            )
        if self.check is not None and not self.check(value):
            raise ConstraintError(f"field '{field}' failed check for value {value!r}")


_NO_DEFAULT = object()


class ForeignKey:
    """Light foreign key: value must exist in the referenced collection."""

    def __init__(self, field: str, ref_collection: str, ref_field: str = '_id'):
        self.field = field
        self.ref_collection = ref_collection
        self.ref_field = ref_field

    def validate(self, db: Any, doc: dict) -> None:
        if self.field not in doc or doc[self.field] is None:
            return
        ref = db.collection(self.ref_collection)
        value = doc[self.field]
        if self.ref_field == '_id':
            if not any(d.get('_id') == value for d in ref._data):
                raise ConstraintError(
                    f"foreign key '{self.field}' -> {self.ref_collection}._id "
                    f"= {value!r} does not exist"
                )
        else:
            if not any(d.get(self.ref_field) == value for d in ref._data):
                raise ConstraintError(
                    f"foreign key '{self.field}' -> {self.ref_collection}."
                    f"{self.ref_field} = {value!r} does not exist"
                )


class Schema:
    """A collection of field rules + foreign keys."""

    def __init__(self) -> None:
        self.rules: dict[str, FieldRule] = {}
        self.fks: list[ForeignKey] = []

    def __bool__(self) -> bool:
        return bool(self.rules or self.fks)

    def add_field(self, field: str, spec: Any) -> None:
        self.rules[field] = FieldRule(spec)

    def add_fk(self, fk: ForeignKey) -> None:
        self.fks.append(fk)

    def validate_insert(self, db: Any, doc: dict, inserting: bool = True) -> None:
        for field, rule in self.rules.items():
            if inserting:
                rule.validate_insert(field, doc)
            else:
                rule.validate_update(field, doc)
        for fk in self.fks:
            fk.validate(db, doc)

    def validate_update(self, db: Any, doc: dict) -> None:
        self.validate_insert(db, doc, inserting=False)

    def fields(self) -> list[str]:
        return list(self.rules.keys())


__all__ = ['Schema', 'FieldRule', 'ForeignKey', 'ConstraintError']
