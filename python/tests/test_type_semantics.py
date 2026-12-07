"""Documented type semantics (TDL #22)."""

from datetime import datetime, timezone
from decimal import Decimal

import pytest

from utinydb import UTinyDB, where


@pytest.fixture
def db():
    return UTinyDB()


class TestEqualitySemantics:
    """Equality follows Python == : 1 == True, 1 == 1.0, '1' != 1."""

    def test_int_equals_bool(self, db):
        db['t'].insert({'v': 1})
        assert db['t'].find({'v': True}) == db['t'].find({'v': 1})

    def test_int_equals_float(self, db):
        db['t'].insert({'v': 1})
        assert len(db['t'].find({'v': 1.0})) == 1

    def test_str_not_equals_int(self, db):
        db['t'].insert({'v': '1'})
        assert len(db['t'].find({'v': 1})) == 0

    def test_fluent_bool_match(self, db):
        db['t'].insert({'flag': True})
        db['t'].insert({'flag': 1})
        # both match: Python equality
        assert len(db['t'].find(where('flag') == True)) == 2  # noqa: E712


class TestOrderingSemantics:
    """Ordering never raises: None < numbers < strings < other (total order)."""

    def test_sort_mixed_types(self, db):
        t = db['t']
        t.insert({'v': 'text'})
        t.insert({'v': None})
        t.insert({'v': 5})
        t.insert({'v': True})
        t.insert({'v': [1, 2]})
        r = t.find(order_by='v')
        kinds = [type(x['v']).__name__ for x in r]
        assert kinds == ['NoneType', 'bool', 'int', 'str', 'list']

    def test_sort_missing_first(self, db):
        t = db['t']
        t.insert({'name': 'has', 'v': 42})
        t.insert({'other': 1})  # no v → missing sorts first
        r = t.find(order_by='v')
        assert 'other' in r[0]
        assert r[1]['v'] == 42

    def test_sort_desc(self, db):
        t = db['t']
        for v in (1, 5, 3):
            t.insert({'v': v})
        r = t.find(order_by='-v')
        assert [x['v'] for x in r] == [5, 3, 1]

    def test_fluent_gt_type_mismatch_returns_false(self, db):
        db['t'].insert({'v': 'text'})
        # str > int never matches (no TypeError leaks)
        assert db['t'].find(where('v') > 10) == []

    def test_between_type_mismatch(self, db):
        db['t'].insert({'v': 'text'})
        assert db['t'].find(where('v').between(1, 10)) == []

    def test_sql_compare_type_mismatch(self, db):
        db['t'].insert({'v': 'text'})
        # SQL: incomparable → no match, no crash
        r = db.sql("SELECT * FROM t WHERE v > 10")
        assert r == []


class TestDatetimeSemantics:
    def test_naive_vs_aware_never_crashes(self, db):
        naive = datetime(2026, 1, 1)
        aware = datetime(2026, 1, 1, tzinfo=timezone.utc)
        t = db['t']
        t.insert({'v': naive})
        t.insert({'v': aware})
        r = t.find(where('v') > datetime(2000, 1, 1))  # may or may not match
        assert isinstance(r, list)
        # sorting mixed naive/aware must not raise
        t.find(order_by='v')

    def test_datetime_roundtrip_preserves_type(self):
        import os
        import tempfile
        fd, path = tempfile.mkstemp(suffix='.json')
        os.close(fd)
        os.unlink(path)
        try:
            db = UTinyDB(path)
            now = datetime(2026, 3, 2, 14, 30, 15)
            db['t'].insert({'v': now})
            db.close()
            db2 = UTinyDB(path)
            doc = db2['t'].find()[0]
            assert doc['v'] == now
            assert isinstance(doc['v'], datetime)
            db2.close()
        finally:
            if os.path.exists(path):
                os.unlink(path)

    def test_aware_datetime_roundtrip(self):
        import os
        import tempfile
        fd, path = tempfile.mkstemp(suffix='.json')
        os.close(fd)
        os.unlink(path)
        try:
            db = UTinyDB(path)
            aware = datetime(2026, 3, 2, 14, 30, 15, tzinfo=timezone.utc)
            db['t'].insert({'v': aware})
            db.close()
            db2 = UTinyDB(path)
            doc = db2['t'].find()[0]
            assert doc['v'] == aware
            assert doc['v'].tzinfo is not None
            db2.close()
        finally:
            if os.path.exists(path):
                os.unlink(path)


class TestSpecialTypeEncoding:
    """On-disk encoding of special types (documented in python/README.md)."""

    def _roundtrip(self, value):
        import os
        import tempfile
        fd, path = tempfile.mkstemp(suffix='.json')
        os.close(fd)
        os.unlink(path)
        try:
            db = UTinyDB(path)
            db['t'].insert({'v': value})
            db.close()
            raw = open(path).read()
            db2 = UTinyDB(path)
            got = db2['t'].find()[0]['v']
            db2.close()
            return got, raw
        finally:
            if os.path.exists(path):
                os.unlink(path)

    def test_bytes(self):
        got, raw = self._roundtrip(b'\x00\xffPNG')
        assert got == b'\x00\xffPNG'
        assert '"$bytes"' in raw

    def test_set(self):
        got, raw = self._roundtrip({'b', 'a'})
        assert got == {'a', 'b'}
        assert '"$set"' in raw

    def test_decimal(self):
        got, raw = self._roundtrip(Decimal('19.99'))
        assert got == Decimal('19.99')
        assert '"$decimal"' in raw

    def test_decimal_query_equality(self):
        import os
        import tempfile
        fd, path = tempfile.mkstemp(suffix='.json')
        os.close(fd)
        os.unlink(path)
        try:
            db = UTinyDB(path)
            db['t'].insert({'price': Decimal('10.50')})
            db.close()
            db2 = UTinyDB(path)
            assert len(db2['t'].find({'price': Decimal('10.50')})) == 1
            db2.close()
        finally:
            if os.path.exists(path):
                os.unlink(path)


class TestSqlTypeSemantics:
    def test_int_float_equality_in_sql(self, db):
        db['t'].insert({'v': 1})
        r = db.sql("SELECT * FROM t WHERE v = 1.0")
        assert len(r) == 1

    def test_bool_stored_as_bool(self, db):
        db['t'].insert({'v': True})
        r = db.sql("SELECT * FROM t WHERE v = 1")
        assert len(r) == 1  # Python equality: True == 1
