"""Spec CSV RFC 4180 (utdb-csv v1) — tests shared with the other builds.

Fixtures live in ../c/tests/fixtures so every language parses the same
binary files: RFC 4180 canonical sample, BOM+semicolon, formula
injection, ragged rows (short/long), missing final CRLF.
"""
import os
import tempfile

from utinydb import UTinyDB

FIXTURES = os.path.join(os.path.dirname(__file__), '..', '..', 'c',
                        'tests', 'fixtures')


def fixture(name: str) -> str:
    return os.path.join(FIXTURES, name)


def tmpf(suffix: str = '.csv') -> str:
    return tempfile.mktemp(suffix=suffix)


class TestCsvRfc4180Export:
    def test_crlf_endings_and_final_crlf(self):
        db = UTinyDB()
        db['t'].insert({'a': 1})
        text = db['t'].to_csv_string()
        assert text.endswith('\r\n')
        assert text.count('\r\n') == 2        # header + 1 row
        assert '\n' not in text.replace('\r\n', '')

    def test_minimal_quoting(self):
        db = UTinyDB()
        db['t'].insert({'plain': 'abc', 'comma': 'x,y', 'quote': 'he said "hi"',
                        'newline': 'a\nb', 'space': ' spaced '})
        text = db['t'].to_csv_string().rstrip('\r\n')
        rows = text.split('\r\n')
        assert '"x,y"' in rows[1]
        assert '"he said ""hi"""' in rows[1]
        assert '"a\nb"' in rows[1]
        # spaces are data, never trimmed and never quoted
        assert ', spaced ' in rows[1]

    def test_id_first_column_and_union(self):
        db = UTinyDB()
        db['t'].insert({'_id': 5, 'b': 1, 'c': 2})
        db['t'].insert({'a': 3})
        text = db['t'].to_csv_string()
        header = text.split('\r\n')[0]
        assert header.startswith('_id,')
        assert header.index('_id') < header.index('b') < header.index('c')
        assert header.index('a') > header.index('_id')

    def test_force_quote_preserves_scalar_lookalikes(self):
        db = UTinyDB()
        db['t'].insert({'n': '007', 't': 'true', 'i': '42', 'f': '3.5',
                        'e': '', 'z': 'null'})
        db2 = UTinyDB()
        db2['t'].from_csv_string(db['t'].to_csv_string())
        doc = db2['t'].find()[0]
        assert doc['n'] == '007'
        assert doc['t'] == 'true'
        assert doc['i'] == '42'
        assert doc['f'] == '3.5'
        assert doc['e'] == ''
        assert doc['z'] == 'null'

    def test_bom_option(self):
        db = UTinyDB()
        db['t'].insert({'a': 1})
        raw = db['t'].to_csv_string(bom=True)
        assert raw.startswith('\ufeff')
        path = tmpf()
        try:
            db['t'].to_csv(path, bom=True)
            with open(path, 'rb') as f:
                assert f.read(3) == b'\xef\xbb\xbf'
            db2 = UTinyDB()
            assert db2['t'].from_csv(path) == 1
            assert db2['t'].find()[0]['a'] == 1
        finally:
            os.unlink(path)

    def test_header_off_and_escape_formulas(self):
        db = UTinyDB()
        db['t'].insert({'cmd': '=1+2', 'add': '+5', 'id': 3})
        text = db['t'].to_csv_string(header=False, escape_formulas=True)
        lines = text.rstrip('\r\n').split('\r\n')
        assert len(lines) == 1                 # no header row
        assert "'=1+2" in lines[0]
        assert "'+5" in lines[0]
        assert ',3' in lines[0]                # numbers untouched
        # without the option the payload is written verbatim
        plain = db['t'].to_csv_string(header=False)
        assert '=1+2' in plain and "'=1+2" not in plain


class TestCsvRfc4180Import:
    def test_inference(self):
        db = UTinyDB()
        assert db['t'].from_csv_string(
            'i,s,b,f,empty\n-3,007,true,2.5,\r\n') == 1
        doc = db['t'].find()[0]
        assert doc['i'] == -3
        assert doc['s'] == '007'               # leading zero -> string
        assert doc['b'] is True
        assert doc['f'] == 2.5
        assert doc['empty'] is None

    def test_quoted_always_string(self):
        db = UTinyDB()
        assert db['t'].from_csv_string('a,b,c,d\n"007","","30","x"\r\n') == 1
        doc = db['t'].find()[0]
        assert doc['a'] == '007'
        assert doc['b'] == ''
        assert doc['c'] == '30'
        assert doc['d'] == 'x'

    def test_ragged_short_pads_null_and_long_fails(self):
        db = UTinyDB()
        assert db['t'].from_csv_string('a,b,c\n1\r\n') == 1
        doc = db['t'].find()[0]
        assert (doc['a'], doc['b'], doc['c']) == (1, None, None)
        # too many cells -> structural error, collection untouched
        assert db['t'].from_csv_string('a,b\n1,2,3\n') == -1
        assert db['t'].count() == 1

    def test_import_atomicity(self):
        db = UTinyDB()
        db['t'].insert({'keep': True})
        assert db['t'].from_csv_string('a,b\n1,2,3\n') == -1
        docs = db['t'].find()
        assert len(docs) == 1 and docs[0]['keep'] is True

    def test_missing_or_duplicate_header_fails(self):
        db = UTinyDB()
        assert db['t'].from_csv_string('a,a\n1,2\n') == -1
        assert db['t'].from_csv_string('1,2\n3,4\n', header=False) == -1
        assert db['t'].count() == 0

    def test_id_policy(self):
        db = UTinyDB()
        assert db['t'].from_csv_string('_id,x\n1,a\n7,b\n') == 2
        assert db['t'].get(1)['x'] == 'a'
        assert db['t'].get(7)['x'] == 'b'
        # invalid id (0) -> auto-assigned; duplicate in file -> auto
        assert db['u'].from_csv_string('_id,x\n0,a\n1,b\n1,c\n') == 3
        assert db['u'].get(0) is None
        assert db['u'].count() == 3

    def test_empty_file_is_zero_not_error(self):
        db = UTinyDB()
        assert db['t'].from_csv_string('') == 0
        assert db['t'].count() == 0

    def test_no_final_crlf_accepted(self):
        db = UTinyDB()
        n = db['t'].from_csv_string('a,b\n1,2')
        assert n == 1
        doc = db['t'].find()[0]
        assert (doc['a'], doc['b']) == (1, 2)


class TestCsvSharedFixtures:
    """Same binary fixtures the C/C++/Java/PHP suites parse."""

    def test_fixture_no_final_crlf(self):
        db = UTinyDB()
        # LF-only, no trailing newline, quoted + bare cells
        assert db['t'].from_csv(fixture('no_final_crlf.csv')) == 2
        rows = db['t'].find()
        assert (rows[0]['a'], rows[0]['b']) == (1, 'x')   # quoted -> str
        assert (rows[1]['a'], rows[1]['b']) == (2, 'y')   # bare -> str

    def test_fixture_ragged(self):
        db = UTinyDB()
        assert db['t'].from_csv(fixture('ragged_short.csv')) == 2
        rows = db['t'].find()
        assert (rows[0]['a'], rows[0]['b'], rows[0]['c']) == (1, 2, None)
        assert (rows[1]['a'], rows[1]['b'], rows[1]['c']) == (3, None, None)
        assert db['t'].from_csv(fixture('ragged_long.csv')) == -1
        assert db['t'].count() == 2            # atomic: imports kept

    def test_fixture_bom_semicolon(self):
        db = UTinyDB()
        assert db['t'].from_csv(fixture('bom_semicolon.csv'),
                                delimiter=';') == 3
        rows = db['t'].find()
        assert (rows[0]['nom'], rows[0]['age'], rows[0]['ville']) == \
            ('Alice', 30, 'Nice')
        assert rows[1]['age'] == 25.5
        assert rows[1]['ville'] == '\u00abParis\u00bb'      # «Paris»
        assert rows[2]['nom'] == 'Chlo\u00e9'
        assert rows[2]['ville'] is None                    # trailing empty

    def test_fixture_injection(self):
        db = UTinyDB()
        assert db['t'].from_csv(fixture('injection.csv')) == 4
        rows = db['t'].find()
        assert rows[0]['name'] == '=1+2'
        assert rows[0]['score'] == 10
        assert rows[3]['name'] == '=HYPERLINK("http://evil","x")'
        # quoted cell stays a string even when it looks like a formula
        assert rows[3]['score'] == '=quoted-stays-string'
        # re-export with protection prefixes dangerous strings
        text = db['t'].to_csv_string(header=False, escape_formulas=True)
        assert "'=1+2" in text
        assert "'+cmd" in text
        assert "'@SUM(A1)" in text
        assert ",-5\r\n" in text               # numeric column stays clean

    def test_fixture_rfc4180_canonical(self):
        db = UTinyDB()
        assert db['t'].from_csv(fixture('rfc4180.csv')) == 3
        rows = db['t'].find()
        assert rows[0]['year'] == 1997
        assert rows[0]['description'] == 'ac, abs, moonroof'
        assert rows[0]['price'] == 3000.0
        # doubled quotes decoded, quoted empty stays a string
        assert rows[1]['model'] == 'Venture "Extended Edition"'
        assert rows[1]['description'] == ''
        assert rows[2]['price'] == 0           # int, not float

    def test_fixture_write_matches_reader(self):
        """Files written by this build parse back with identical types."""
        db = UTinyDB()
        db['t'].insert({'_id': 4, 'n': 12, 'f': -0.5, 'b': False,
                        's': 'hi,there', 'empty': None}, preserve_id=True)
        path = tmpf()
        try:
            db['t'].to_csv(path)
            db2 = UTinyDB()
            assert db2['t'].from_csv(path) == 1
            doc = db2['t'].get(4)
            assert doc['n'] == 12
            assert doc['f'] == -0.5
            assert doc['b'] is False
            assert doc['s'] == 'hi,there'
            assert doc['empty'] is None
        finally:
            os.unlink(path)
