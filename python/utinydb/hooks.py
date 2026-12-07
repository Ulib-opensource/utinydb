"""Before/after middleware hooks."""

from __future__ import annotations

from typing import Any, Callable


class HookManager:
    """Manages before/after hooks for a collection."""

    def __init__(self):
        self._hooks: dict[str, list[Callable]] = {}

    def register(self, event: str, fn: Callable) -> None:
        self._hooks.setdefault(event, []).append(fn)

    def run(self, event: str, data: Any) -> Any:
        for fn in self._hooks.get(event, []):
            result = fn(data)
            if result is not None:
                data = result
        return data

    def before(self, operation: str) -> Callable:
        """Decorator: @collection.before('insert')"""
        def decorator(fn: Callable) -> Callable:
            self.register(f'before_{operation}', fn)
            return fn
        return decorator

    def after(self, operation: str) -> Callable:
        """Decorator: @collection.after('insert')"""
        def decorator(fn: Callable) -> Callable:
            self.register(f'after_{operation}', fn)
            return fn
        return decorator
