"""SQL: EXPLAIN, planner, CASE WHEN, arithmetic, nested columns (TDL #7, #8, #9, #20, #21)."""

import pytest

from utinydb import UTinyDB, SQLError, QueryError


@pytest.fixture
def db():
    d = UTinyDB()
    u = d['users']
    u.insert({'name': 'Alice', 'age': 30, 'role': 'admin',
              'address': {'city': 'Paris', 'zip': '75001'}})
    u.insert({'name': 'Bob', 'age': 20, 'role': 'user',
              'address': {'city': 'Lyon', 'zip': '69001'}})
    u.insert({'name': 'Carol', 'age': 40, 'role': 'user',
              'address': {'city': 'Nice', 'zip': '06000'}})
    d['teams'].insert({'code': 't1', 'name': 'Team 1'})
    u.update({'name': 'Alice'}, {'team': 't1'})
    return d


class TestExplain:
    def test_explain_full_scan(self, db):
        plan = db.explain("SELECT * FROM users WHERE name = 'Alice'")
        assert plan[0] == {'operation': 'SCAN', 'table': 'users',
                           'index': None, 'type': 'full scan'}

    def test_explain_index_lookup(self, db):
        db['users'].create_index('age')
        plan = db.explain("SELECT * FROM users WHERE age = 30")
        assert plan[0]['type'] == 'index lookup'
        assert plan[0]['index'] == 'age'

    def test_explain_via_sql(self, db):
        plan = db.sql("EXPLAIN SELECT * FROM users WHERE name = 'x'")
        assert plan[0]['operation'] == 'SCAN'

    def test_explain_join_plan(self, db):
        plan = db.explain(
            "SELECT * FROM users JOIN teams ON users.team = teams.code")
        ops = [s['operation'] for s in plan]
        assert 'SCAN' in ops and 'JOIN' in ops
        join = [s for s in plan if s['operation'] == 'JOIN'][0]
        assert join['strategy'] == 'nested loop'
        assert join['type'] == 'JOIN'

    def test_explain_sort_limit(self, db):
        plan = db.explain("SELECT * FROM users ORDER BY age DESC LIMIT 2")
        ops = [s['operation'] for s in plan]
        assert 'SORT' in ops and 'LIMIT' in ops

    def test_explain_unknown_table(self, db):
        with pytest.raises(SQLError, match='Unknown table'):
            db.explain("SELECT * FROM ghost")

    def test_explain_does_not_execute(self, db):
        before = db['users'].count()
        db.explain("DELETE FROM users")
        assert db['users'].count() == before

    def test_explain_update_delete(self, db):
        db['users'].create_index('age')
        plan = db.explain("UPDATE users SET age = 1 WHERE age = 30")
        assert plan[0]['operation'] == 'UPDATE'
        assert plan[0]['index'] == 'age'
        plan = db.explain("DELETE FROM users WHERE age = 30")
        assert plan[0]['operation'] == 'DELETE'


class TestPlanner:
    def test_index_used_for_equality(self, db):
        db['users'].create_index('name')
        # results identical with or without index
        r_idx = db.sql("SELECT name FROM users WHERE name = 'Bob'")
        db['users'].drop_index('name')
        r_scan = db.sql("SELECT name FROM users WHERE name = 'Bob'")
        assert r_idx == r_scan == [{'name': 'Bob'}]

    def test_index_used_with_params(self, db):
        db['users'].create_index('age')
        r = db.sql("SELECT name FROM users WHERE age = ?", 40)
        assert r == [{'name': 'Carol'}]

    def test_composite_index(self, db):
        db['users'].create_index(['name', 'age'])
        plan = db.explain("SELECT * FROM users WHERE name = 'Alice' AND age = 30")
        assert plan[0]['type'] == 'index lookup'
        r = db.sql("SELECT name FROM users WHERE name = 'Alice' AND age = 30")
        assert len(r) == 1

    def test_and_with_extra_conditions_still_correct(self, db):
        db['users'].create_index('role')
        r = db.sql("SELECT name FROM users WHERE role = 'user' AND age > 25")
        assert [x['name'] for x in r] == ['Carol']

    def test_update_uses_index(self, db):
        db['users'].create_index('age')
        n = db.sql_exec("UPDATE users SET role = 'x' WHERE age = 20")
        assert n == 1
        assert db.sql_one("SELECT role FROM users WHERE name = 'Bob'")['role'] == 'x'

    def test_delete_keeps_index_consistent(self, db):
        db['users'].create_index('age')
        db.sql_exec("DELETE FROM users WHERE age = 20")
        # index no longer returns the deleted doc
        col = db['users']
        found = col._indexes['age'].find(20)
        assert found == []
        db.sql("INSERT INTO users (name, age) VALUES ('Zed', 20)")
        assert len(col._indexes['age'].find(20)) == 1


class TestCaseWhen:
    def test_searched_case(self, db):
        r = db.sql("SELECT name, CASE WHEN age >= 30 THEN 'senior' "
                   "ELSE 'junior' END AS grp FROM users ORDER BY name")
        groups = {row['name']: row['grp'] for row in r}
        assert groups == {'Alice': 'senior', 'Bob': 'junior', 'Carol': 'senior'}

    def test_case_elif(self, db):
        r = db.sql("SELECT name, CASE WHEN age < 25 THEN 'young' "
                   "WHEN age < 35 THEN 'mid' ELSE 'old' END AS g "
                   "FROM users ORDER BY name")
        groups = {row['name']: row['g'] for row in r}
        assert groups == {'Alice': 'mid', 'Bob': 'young', 'Carol': 'old'}

    def test_case_else_default(self, db):
        r = db.sql("SELECT name, CASE WHEN age > 100 THEN 'x' END AS g "
                   "FROM users WHERE name = 'Bob'")
        assert r[0]['g'] is None

    def test_simple_case(self, db):
        r = db.sql("SELECT name, CASE role WHEN 'admin' THEN 1 ELSE 0 END AS is_admin "
                   "FROM users ORDER BY name")
        assert [row['is_admin'] for row in r] == [1, 0, 0]

    def test_case_in_where(self, db):
        r = db.sql("SELECT name FROM users WHERE "
                   "CASE WHEN age >= 30 THEN 1 ELSE 0 END = 1 ORDER BY name")
        assert [x['name'] for x in r] == ['Alice', 'Carol']

    def test_case_needs_when(self):
        db = UTinyDB()
        with pytest.raises(SQLError, match='WHEN'):
            db.sql("SELECT CASE END FROM users")


class TestArithmetic:
    def test_select_mul(self, db):
        r = db.sql("SELECT name, age * 2 AS double_age FROM users "
                   "WHERE name = 'Bob'")
        assert r[0]['double_age'] == 40

    def test_select_precedence(self, db):
        r = db.sql("SELECT 1 + 2 * 3 AS v")
        assert r[0]['v'] == 7

    def test_select_parens(self, db):
        r = db.sql("SELECT (1 + 2) * 3 AS v")
        assert r[0]['v'] == 9

    def test_division(self, db):
        r = db.sql("SELECT 10 / 4 AS v")
        assert r[0]['v'] == 2.5

    def test_division_by_zero(self, db):
        with pytest.raises(SQLError, match='division by zero'):
            db.sql("SELECT 1 / 0 AS v")

    def test_where_arithmetic(self, db):
        r = db.sql("SELECT name FROM users WHERE age + 10 > 45 ORDER BY name")
        assert [x['name'] for x in r] == ['Carol']

    def test_update_arithmetic(self, db):
        db.sql_exec("UPDATE users SET age = age + 1 WHERE name = 'Bob'")
        assert db.sql_one("SELECT age FROM users WHERE name = 'Bob'")['age'] == 21


class TestNestedColumns:
    def test_select_nested(self, db):
        r = db.sql("SELECT address.city AS city FROM users ORDER BY city")
        assert [x['city'] for x in r] == ['Lyon', 'Nice', 'Paris']

    def test_select_nested_no_alias(self, db):
        r = db.sql("SELECT address.city FROM users WHERE name = 'Alice'")
        assert r[0]['city'] == 'Paris'

    def test_where_nested(self, db):
        r = db.sql("SELECT name FROM users WHERE address.city = 'Nice'")
        assert [x['name'] for x in r] == ['Carol']

    def test_update_nested_path(self, db):
        db.sql_exec("UPDATE users SET address.city = 'Toulouse' WHERE name = 'Bob'")
        doc = db['users'].find_one({'name': 'Bob'})
        assert doc['address']['city'] == 'Toulouse'
        assert doc['address']['zip'] == '69001'  # untouched

    def test_projection_dot_notation(self, db):
        r = db['users'].find(fields=['name', 'address.city'])
        row = [x for x in r if x['name'] == 'Alice'][0]
        assert row['address'] == {'city': 'Paris'}
        assert 'zip' not in row['address']
        assert 'age' not in row

    def test_projection_keeps_id(self, db):
        r = db['users'].find(fields=['address.zip'])
        assert '_id' in r[0]

    def test_exclude_dot_notation(self, db):
        r = db['users'].find(exclude=['address.zip', 'role'])
        row = [x for x in r if x['name'] == 'Alice'][0]
        assert 'zip' not in row['address']
        assert 'city' in row['address']
        assert 'role' not in row

    def test_nested_dot_query(self, db):
        r = db['users'].find({'address.city': 'Paris'})
        assert len(r) == 1


class TestQueryCostLimit:
    def test_limit_not_hit_by_small_queries(self):
        db = UTinyDB(max_query_rows=1000)
        for i in range(10):
            db['t'].insert({'v': i})
        assert len(db.sql("SELECT * FROM t")) == 10

    def test_limit_aborts_expensive_scan(self):
        db = UTinyDB(max_query_rows=5)
        for i in range(10):
            db['t'].insert({'v': i})
        with pytest.raises(SQLError, match='cost limit'):
            db.sql("SELECT * FROM t WHERE v >= 0")

    def test_limit_counts_joins(self):
        db = UTinyDB(max_query_rows=10)
        for i in range(5):
            db['a'].insert({'x': i})
            db['b'].insert({'y': i})
        with pytest.raises(SQLError, match='cost limit'):
            db.sql("SELECT * FROM a JOIN b ON a.x = b.y")


class TestSqlSecurity:
    def test_no_dynamic_code_paths(self):
        import utinydb, pathlib, re
        root = pathlib.Path(utinydb.__file__).parent
        for py in root.rglob('*.py'):
            src = py.read_text()
            assert not re.search(r'(?<![\w.])eval\s*\(', src), py
            assert not re.search(r'(?<![\w.])exec\s*\(', src), py
            assert 'os.system' not in src
            assert 'subprocess' not in src

    def test_missing_param_raises(self, db):
        with pytest.raises(SQLError, match='parameters'):
            db.sql("SELECT * FROM users WHERE age > ?")

    def test_bad_syntax_raises_clean_error(self, db):
        with pytest.raises(SQLError, match='syntax'):
            db.sql("SELEC * FROM users")

    def test_unknown_function_raises(self, db):
        with pytest.raises(SQLError):
            db.sql("SELECT FOO(age) FROM users")
