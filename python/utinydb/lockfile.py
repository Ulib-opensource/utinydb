"""Optional inter-process file lock (POSIX flock / Windows locking).

Enabled with ``UTinyDB(path, file_lock=True)``:

* an exclusive, non-blocking lock is taken on ``<path>.lock`` when the
  database opens and held until ``close()``;
* a second process (or a second ``UTinyDB`` instance in the same process)
  opening the same file raises ``StorageError``;
* without ``file_lock=True`` UTinyDB is **not** multi-process safe — two
  writers can interleave and lose data (documented limitation).

The lock file itself is left in place on close (unlinking lock files is
racy across processes).
"""

from __future__ import annotations

import os

from .errors import StorageError


class FileLock:
    """Advisory lock on ``path + '.lock'``."""

    def __init__(self, path: str):
        self.lock_path = path + '.lock'
        self._fh = None
        self._held = False

    @property
    def held(self) -> bool:
        return self._held

    def acquire(self) -> None:
        if self._held:
            return
        try:
            fh = open(self.lock_path, 'a+')
        except OSError as e:
            raise StorageError(f"Cannot open lock file {self.lock_path}: {e}") from e
        try:
            if os.name == 'nt':
                import msvcrt
                fh.seek(0)
                msvcrt.locking(fh.fileno(), msvcrt.LK_NBLCK, 1)
            else:
                import fcntl
                fcntl.flock(fh.fileno(), fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError as e:
            fh.close()
            raise StorageError(
                f"Database is locked by another process ({self.lock_path})"
            ) from e
        self._fh = fh
        self._held = True

    def release(self) -> None:
        if not self._held:
            return
        fh = self._fh
        self._fh = None
        self._held = False
        if fh is None:
            return
        try:
            if os.name == 'nt':
                import msvcrt
                fh.seek(0)
                msvcrt.locking(fh.fileno(), msvcrt.LK_UNLCK, 1)
            else:
                import fcntl
                fcntl.flock(fh.fileno(), fcntl.LOCK_UN)
        except OSError:
            pass
        finally:
            fh.close()

    def __enter__(self) -> FileLock:
        self.acquire()
        return self

    def __exit__(self, *exc: object) -> None:
        self.release()


__all__ = ['FileLock']
