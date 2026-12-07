"""JSON file storage with atomic writes and special type support."""

from __future__ import annotations

import json
import os
import tempfile
from base64 import b64decode, b64encode
from datetime import date, datetime, time
from decimal import Decimal
from typing import Any


class UTinyDBEncoder(json.JSONEncoder):
    """JSON encoder with support for special Python types."""

    def default(self, obj: Any) -> Any:
        if isinstance(obj, datetime):
            return {'$datetime': obj.isoformat()}
        if isinstance(obj, date):
            return {'$date': obj.isoformat()}
        if isinstance(obj, time):
            return {'$time': obj.isoformat()}
        if isinstance(obj, bytes):
            return {'$bytes': b64encode(obj).decode('ascii')}
        if isinstance(obj, set):
            return {'$set': sorted(obj, key=str)}
        if isinstance(obj, Decimal):
            return {'$decimal': str(obj)}
        return super().default(obj)


def _decode_hook(obj: dict) -> Any:
    if len(obj) == 1:
        if '$datetime' in obj:
            return datetime.fromisoformat(obj['$datetime'])
        if '$date' in obj:
            return date.fromisoformat(obj['$date'])
        if '$time' in obj:
            return time.fromisoformat(obj['$time'])
        if '$bytes' in obj:
            return b64decode(obj['$bytes'])
        if '$set' in obj:
            return set(obj['$set'])
        if '$decimal' in obj:
            return Decimal(obj['$decimal'])
    return obj


class Storage:
    """Handles reading/writing to a JSON file."""

    def __init__(self, path: str | None = None, pretty: bool = True,
                 backup: bool = False, encoding: str = 'utf-8'):
        self.path = path
        self.pretty = pretty
        self.backup = backup
        self.encoding = encoding

    def load(self) -> dict:
        if self.path is None:
            return {}
        if not os.path.exists(self.path):
            return {}
        with open(self.path, 'r', encoding=self.encoding) as f:
            content = f.read().strip()
            if not content:
                return {}
            return json.loads(content, object_hook=_decode_hook)

    def save(self, data: dict) -> None:
        if self.path is None:
            return
        if self.backup and os.path.exists(self.path):
            backup_path = self.path + '.bak'
            with open(self.path, 'r', encoding=self.encoding) as src:
                with open(backup_path, 'w', encoding=self.encoding) as dst:
                    dst.write(src.read())

        indent = 2 if self.pretty else None
        content = json.dumps(data, cls=UTinyDBEncoder, indent=indent, ensure_ascii=False)

        # Atomic write: write to temp file then rename
        dir_name = os.path.dirname(os.path.abspath(self.path))
        fd, tmp_path = tempfile.mkstemp(dir=dir_name, suffix='.tmp')
        try:
            with os.fdopen(fd, 'w', encoding=self.encoding) as f:
                f.write(content)
            os.replace(tmp_path, self.path)
        except Exception:
            try:
                os.unlink(tmp_path)
            except OSError:
                pass
            raise

    def size(self) -> int:
        if self.path and os.path.exists(self.path):
            return os.path.getsize(self.path)
        return 0
