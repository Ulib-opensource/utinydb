"""Pluggable storage backends and middlewares (TDL #4, #5, #16, #17)."""

import os
import tempfile

import pytest

from utinydb import (
    UTinyDB,
    UTinyDBError,
    JSONStorage,
    MemoryStorage,
    CachingMiddleware,
    CompressionMiddleware,
    EncryptionMiddleware,
    StorageError,
    SerializationError,
)


def tmp_path_json():
    fd, path = tempfile.mkstemp(suffix='.json')
    os.close(fd)
    os.unlink(path)
    return path


class TestPluggableStorage:
    def test_memory_storage(self):
        db = UTinyDB(storage=MemoryStorage())
        db['users'].insert({'name': 'Alice'})
        assert db['users'].count() == 1

    def test_memory_storage_no_file(self):
        db = UTinyDB(storage=MemoryStorage())
        db['users'].insert({'name': 'Alice'})
        assert db.size() == 0

    def test_json_storage_explicit(self):
        path = tmp_path_json()
        try:
            store = JSONStorage(path, pretty=False)
            db = UTinyDB(storage=store)
            db['users'].insert({'name': 'Alice'})
            db.close()
            assert os.path.exists(path)
            raw = open(path).read()
            assert '\n' not in raw
        finally:
            if os.path.exists(path):
                os.unlink(path)

    def test_custom_backend(self):
        class DictBackend(JSONStorage):
            def __init__(self):
                super().__init__(path=None)
                self.payload = {}

            def load(self):
                return dict(self.payload)

            def save(self, data, meta=None):
                self.payload = dict(data)
                if meta is not None:
                    self.payload['_meta'] = dict(meta)

        backend = DictBackend()
        db = UTinyDB(storage=backend)
        db['users'].insert({'name': 'Alice'})
        assert 'users' in backend.payload
        assert '_meta' in backend.payload


class TestCodecs:
    def test_compression_roundtrip(self):
        path = tmp_path_json()
        try:
            db = UTinyDB(path, middlewares=[CompressionMiddleware()])
            db['users'].insert({'name': 'Alice', 'blob': 'x' * 500})
            db.close()
            content = open(path).read()
            assert content.startswith('UTDBZ1:')
            db2 = UTinyDB(path, middlewares=[CompressionMiddleware()])
            assert db2['users'].count() == 1
            db2.close()
        finally:
            if os.path.exists(path):
                os.unlink(path)

    def test_compression_reads_plain_files(self):
        path = tmp_path_json()
        try:
            db = UTinyDB(path)
            db['users'].insert({'name': 'Alice'})
            db.close()
            # plain file loads even when a codec is configured
            db2 = UTinyDB(path, middlewares=[CompressionMiddleware()])
            assert db2['users'].count() == 1
            db2.close()
        finally:
            if os.path.exists(path):
                os.unlink(path)

    def test_encryption_roundtrip(self):
        path = tmp_path_json()
        try:
            db = UTinyDB(path, middlewares=[EncryptionMiddleware('s3cret')])
            db['users'].insert({'name': 'Alice', 'ssn': '123-45-6789'})
            db.close()
            content = open(path).read()
            assert content.startswith('UTDBE1:')
            assert '123-45-6789' not in content
            db2 = UTinyDB(path, middlewares=[EncryptionMiddleware('s3cret')])
            assert db2['users'].find()[0]['ssn'] == '123-45-6789'
            db2.close()
        finally:
            if os.path.exists(path):
                os.unlink(path)

    def test_encryption_requires_passphrase(self):
        with pytest.raises(UTinyDBError):
            EncryptionMiddleware('')

    def test_codec_requires_json_storage(self):
        with pytest.raises(UTinyDBError):
            UTinyDB(storage=MemoryStorage(),
                   middlewares=[CompressionMiddleware()])


class TestCachingMiddleware:
    def test_write_through_cache(self):
        path = tmp_path_json()
        try:
            mw = CachingMiddleware()
            db = UTinyDB(path, storage=JSONStorage(path), middlewares=[mw])
            db['users'].insert({'name': 'Alice'})
            db.close()
            # second open with same middleware instance: cache is warm
            db2 = UTinyDB(storage=mw)
            assert db2['users'].count() == 1
        finally:
            if os.path.exists(path):
                os.unlink(path)

    def test_invalidate_forces_reread(self):
        path = tmp_path_json()
        try:
            mw = CachingMiddleware(JSONStorage(path))
            assert mw.load() == {}
            mw.save({'users': [{'_id': 1, 'name': 'A'}]}, {'version': 1})
            assert mw.load()['users'][0]['name'] == 'A'
            mw.invalidate()
            # external rewrite
            import json
            with open(path, 'w') as f:
                json.dump({'users': [{'_id': 1, 'name': 'B'}]}, f)
            assert mw.load()['users'][0]['name'] == 'B'
        finally:
            if os.path.exists(path):
                os.unlink(path)

    def test_unbound_middleware_raises(self):
        mw = CachingMiddleware()
        with pytest.raises(UTinyDBError):
            mw.load()


class TestAtomicWrite:
    def test_no_tmp_left_behind(self):
        path = tmp_path_json()
        try:
            db = UTinyDB(path)
            db['users'].insert({'name': 'Alice'})
            db.close()
            leftovers = [f for f in os.listdir(os.path.dirname(path) or '.')
                         if f.endswith('.tmp') and f.startswith(os.path.basename(path))]
            assert leftovers == []
        finally:
            if os.path.exists(path):
                os.unlink(path)

    def test_save_keeps_valid_json_on_success(self):
        path = tmp_path_json()
        try:
            db = UTinyDB(path)
            db['users'].insert({'name': 'Alice'})
            db.save()
            import json
            data = json.load(open(path))
            assert 'users' in data and '_meta' in data
            assert data['_meta']['version'] == 1
            db.close()
        finally:
            if os.path.exists(path):
                os.unlink(path)

    def test_corrupt_file_raises_serialization_error(self):
        path = tmp_path_json()
        try:
            with open(path, 'w') as f:
                f.write('{ not json')
            with pytest.raises(SerializationError):
                UTinyDB(path)
        finally:
            os.unlink(path)

    def test_root_must_be_object(self):
        path = tmp_path_json()
        try:
            with open(path, 'w') as f:
                f.write('[1, 2, 3]')
            with pytest.raises(SerializationError):
                UTinyDB(path)
        finally:
            os.unlink(path)


class TestFileLock:
    def test_exclusive_lock(self):
        path = tmp_path_json()
        try:
            a = UTinyDB(path, file_lock=True)
            with pytest.raises(StorageError):
                UTinyDB(path, file_lock=True)
            a.close()
            # released on close → can open again
            b = UTinyDB(path, file_lock=True)
            b.close()
        finally:
            for p in (path, path + '.lock'):
                if os.path.exists(p):
                    os.unlink(p)

    def test_no_lock_by_default(self):
        path = tmp_path_json()
        try:
            a = UTinyDB(path)
            b = UTinyDB(path)  # no error without file_lock
            a.close()
            b.close()
        finally:
            if os.path.exists(path):
                os.unlink(path)

    def test_context_manager_releases_lock(self):
        path = tmp_path_json()
        try:
            with UTinyDB(path, file_lock=True) as db:
                db['t'].insert({'a': 1})
            c = UTinyDB(path, file_lock=True)
            c.close()
        finally:
            for p in (path, path + '.lock'):
                if os.path.exists(p):
                    os.unlink(p)


class TestExternalModification:
    def test_changed_externally_false_after_save(self):
        path = tmp_path_json()
        try:
            db = UTinyDB(path)
            db['users'].insert({'name': 'Alice'})
            assert db.changed_externally() is False
            db.close()
        finally:
            if os.path.exists(path):
                os.unlink(path)

    def test_detects_external_edit_and_reload(self):
        path = tmp_path_json()
        try:
            db = UTinyDB(path)
            db['users'].insert({'name': 'Alice'})
            import json
            import time
            time.sleep(0.01)
            data = json.load(open(path))
            data['users'].append({'_id': 99, 'name': 'Manual'})
            with open(path, 'w') as f:
                json.dump(data, f)
            assert db.changed_externally() is True
            db.reload()
            assert db['users'].count() == 2
            assert db.changed_externally() is False
            db.close()
        finally:
            if os.path.exists(path):
                os.unlink(path)
