"""SQL executor — runs parsed SQL AST against in-memory data."""

from __future__ import annotations

import copy
import re
from typing import Any, TYPE_CHECKING

from .parser import (
    SQLError, SelectStmt, InsertStmt, UpdateStmt, DeleteStmt, ExplainStmt,
    ColumnRef, FuncCall, BinOp, UnaryOp, ValueList, SubQuery,
    Param, NamedParam, CaseNode, _AliasedExpr,
)
from ..query import _resolve, _MISSING

if TYPE_CHECKING:
    from ..database import UTinyDB


class SQLExecutor:
    """Execute parsed SQL statements against a UTinyDB instance."""

    def __init__(self, db: UTinyDB):
        self.db = db

    def execute(self, stmt: Any, args: tuple = (), kwargs: dict | None = None) -> Any:
        self.args = args
        self.kwargs = kwargs or {}
        self._examined = 0

        if isinstance(stmt, ExplainStmt):
            return self._explain(stmt.stmt)
        if isinstance(stmt, SelectStmt):
            return self._exec_select(stmt)
        elif isinstance(stmt, InsertStmt):
            return self._exec_insert(stmt)
        elif isinstance(stmt, UpdateStmt):
            return self._exec_update(stmt)
        elif isinstance(stmt, DeleteStmt):
            return self._exec_delete(stmt)
        raise SQLError(f"Unknown statement type: {type(stmt)}")

    def explain(self, stmt: Any, args: tuple = (), kwargs: dict | None = None) -> list[dict]:
        """Return the execution plan of a parsed statement (no execution)."""
        self.args = args
        self.kwargs = kwargs or {}
        self._examined = 0
        if isinstance(stmt, ExplainStmt):
            stmt = stmt.stmt
        return self._explain(stmt)

    # ── Query cost budget ──

    def _examine(self, n: int) -> None:
        limit = getattr(self.db, '_max_query_rows', None)
        if limit is None:
            return
        self._examined += n
        if self._examined > limit:
            raise SQLError(
                f"query cost limit exceeded: examined {self._examined} rows, "
                f"max_query_rows={limit}"
            )

    # ── Planner: index selection ──

    def _extract_equality(self, where: Any, base: str | None) -> dict:
        """Collect top-level AND equalities on the base table (raw exprs)."""
        out: dict = {}
        if where is None:
            return out

        def walk(expr: Any) -> None:
            if isinstance(expr, BinOp) and expr.op == 'AND':
                walk(expr.left)
                walk(expr.right)
            elif isinstance(expr, BinOp) and expr.op == '=':
                left = expr.left
                if not isinstance(left, ColumnRef):
                    return
                if left.table is not None and base is not None and left.table != base:
                    return  # qualifier belongs to a joined table
                if left.name == '*' or '.' in left.name:
                    return
                right = expr.right
                if isinstance(right, (ColumnRef, FuncCall, SubQuery, ValueList)):
                    return  # column = column / subquery is not indexable
                out[left.name] = right

        walk(where)
        return out

    def _literal(self, v: Any) -> Any:
        """Resolve a raw equality RHS to a literal (params resolved)."""
        if isinstance(v, Param):
            return self._get_param(v)
        if isinstance(v, NamedParam):
            return self._get_named_param(v)
        if isinstance(v, (int, float, str, bool)) or v is None:
            return v
        return _MISSING

    def _find_index(self, table: str, fields: set) -> str | None:
        """Return the index key usable for ``fields``, or None (full scan)."""
        if not fields or table not in self.db._data:
            return None
        col = self.db.collection(table)
        for key, idx in col._indexes.items():
            key_fields = key.split(',')
            if len(key_fields) == 1:
                if key_fields[0] in fields:
                    return key
            else:
                # composite: every index field must be constrained
                if set(key_fields) <= fields:
                    return key
        return None

    def _scan_docs(self, table: str, where: Any, base: str | None) -> list[dict] | None:
        """Use an index when possible; None means 'plain full scan'."""
        raw_eq = self._extract_equality(where, base)
        if not raw_eq:
            return None
        idx_key = self._find_index(table, set(raw_eq))
        if idx_key is None:
            return None
        subset = {}
        for f in idx_key.split(','):
            val = self._literal(raw_eq[f])
            if val is _MISSING:
                return None
            subset[f] = val
        col = self.db.collection(table)
        return col._find_raw(subset)

    # ── SELECT ──

    def _exec_select(self, stmt: SelectStmt) -> list[dict]:
        # Build row set from FROM + JOINs (index-aware scan on the base table)
        if stmt.table is None:
            # No FROM — e.g. SELECT 1+1
            rows = [{}]
        else:
            base = stmt.table_alias or stmt.table
            docs = self._scan_docs(stmt.table, stmt.where, base)
            rows = self._get_table(stmt.table, stmt.table_alias, docs=docs)

        # JOINs
        for join in stmt.joins:
            rows = self._exec_join(rows, join)

        # WHERE
        if stmt.where is not None:
            rows = [r for r in rows if self._eval_expr(stmt.where, r)]

        # GROUP BY
        if stmt.group_by:
            rows = self._exec_group_by(rows, stmt)
        else:
            # Check if we have aggregate functions without GROUP BY
            has_agg = any(isinstance(c, FuncCall) for c in stmt.columns)
            if has_agg and rows:
                rows = self._exec_aggregate_no_group(rows, stmt)
            else:
                # Regular SELECT — apply column projection
                rows = self._project_columns(rows, stmt)

        # HAVING (applied after GROUP BY)
        # Already handled inside _exec_group_by

        # DISTINCT
        if stmt.distinct:
            seen = []
            unique_rows = []
            for r in rows:
                key = tuple(sorted(r.items()))
                if key not in seen:
                    seen.append(key)
                    unique_rows.append(r)
            rows = unique_rows

        # ORDER BY
        if stmt.order_by:
            rows = self._exec_order_by(rows, stmt.order_by)

        # OFFSET
        if stmt.offset is not None:
            rows = rows[stmt.offset:]

        # LIMIT
        if stmt.limit is not None:
            rows = rows[:stmt.limit]

        # UNION
        if stmt.union is not None:
            other_rows = self._exec_select(stmt.union)
            if stmt.union_all:
                rows = rows + other_rows
            else:
                # Deduplicate
                for r in other_rows:
                    key = tuple(sorted(r.items()))
                    if not any(tuple(sorted(existing.items())) == key for existing in rows):
                        rows.append(r)

        return rows

    def _get_table(self, name: str, alias: str | None = None,
                   docs: list[dict] | None = None) -> list[dict]:
        if name not in self.db._data:
            raise SQLError(f"Unknown table: '{name}'")
        source = self.db._data[name] if docs is None else docs
        self._examine(len(source))
        prefix = alias or name
        rows = []
        for doc in source:
            row = {}
            for k, v in doc.items():
                row[f'{prefix}.{k}'] = v
                row[k] = v
            rows.append(row)
        return rows

    def _exec_join(self, left_rows: list[dict], join: JoinClause) -> list[dict]:
        right_name = join.table
        if right_name not in self.db._data:
            raise SQLError(f"Unknown table: '{right_name}'")
        right_prefix = join.alias or right_name
        self._examine(len(left_rows) * len(self.db._data[right_name]))

        result = []
        for left in left_rows:
            matched = False
            for right_doc in self.db._data[right_name]:
                # Build combined row
                combined = dict(left)
                for k, v in right_doc.items():
                    combined[f'{right_prefix}.{k}'] = v
                    # Only set bare key if not already present from left
                    if k not in combined or k in right_doc:
                        pass  # bare keys can conflict, use prefixed access

                if self._eval_expr(join.on, combined):
                    result.append(combined)
                    matched = True

            if not matched and join.type == 'LEFT JOIN':
                # Add left row with NULLs for right side
                combined = dict(left)
                if self.db._data.get(right_name):
                    sample = self.db._data[right_name][0]
                    for k in sample:
                        combined[f'{right_prefix}.{k}'] = None
                result.append(combined)

        return result

    def _project_columns(self, rows: list[dict], stmt: SelectStmt) -> list[dict]:
        if not stmt.columns:
            return rows

        # Check if it's SELECT *
        if len(stmt.columns) == 1 and isinstance(stmt.columns[0], ColumnRef) and stmt.columns[0].name == '*' and stmt.columns[0].table is None:
            # Return clean rows (strip prefixed keys if no joins)
            if stmt.table and not stmt.joins:
                result = []
                for row in rows:
                    clean = {}
                    prefix = (stmt.table_alias or stmt.table) + '.'
                    for k, v in row.items():
                        if '.' not in k:
                            clean[k] = v
                    result.append(clean)
                return result
            return rows

        result = []
        for row in rows:
            new_row = {}
            for col in stmt.columns:
                if isinstance(col, CaseNode):
                    val = self._eval_value(col, row)
                    new_row[col.alias or 'case'] = val
                elif isinstance(col, _AliasedExpr):
                    val = self._eval_value(col.expr, row)
                    new_row[col.alias or 'expr'] = val
                elif isinstance(col, ColumnRef):
                    if col.name == '*':
                        if col.table:
                            prefix = col.table + '.'
                            for k, v in row.items():
                                if k.startswith(prefix):
                                    bare = k[len(prefix):]
                                    new_row[bare] = v
                        else:
                            for k, v in row.items():
                                if '.' not in k:
                                    new_row[k] = v
                    else:
                        val = self._resolve_col(col, row)
                        out_name = col.alias or col.name
                        new_row[out_name] = val
                elif isinstance(col, FuncCall):
                    val = self._eval_func(col, [row])
                    out_name = col.alias or f'{col.name}({col.arg.name if col.arg else "*"})'
                    new_row[out_name] = val
            result.append(new_row)
        return result

    def _exec_aggregate_no_group(self, rows: list[dict], stmt: SelectStmt) -> list[dict]:
        """Execute aggregation when no GROUP BY (whole table is one group)."""
        result_row = {}
        for col in stmt.columns:
            if isinstance(col, FuncCall):
                val = self._eval_func(col, rows)
                out_name = col.alias or f'{col.name}({col.arg.name if col.arg else "*"})'
                result_row[out_name] = val
            elif isinstance(col, CaseNode):
                result_row[col.alias or 'case'] = (
                    self._eval_value(col, rows[0]) if rows else None
                )
            elif isinstance(col, _AliasedExpr):
                result_row[col.alias or 'expr'] = (
                    self._eval_value(col.expr, rows[0]) if rows else None
                )
            elif isinstance(col, ColumnRef):
                val = self._resolve_col(col, rows[0]) if rows else None
                out_name = col.alias or col.name
                result_row[out_name] = val
        return [result_row]

    def _exec_group_by(self, rows: list[dict], stmt: SelectStmt) -> list[dict]:
        # Group rows
        groups: dict[tuple, list[dict]] = {}
        for row in rows:
            key = tuple(self._resolve_col(gb, row) for gb in stmt.group_by)
            groups.setdefault(key, []).append(row)

        result = []
        for key, group_rows in groups.items():
            row = {}
            for col in stmt.columns:
                if isinstance(col, ColumnRef):
                    val = self._resolve_col(col, group_rows[0])
                    out_name = col.alias or col.name
                    row[out_name] = val
                elif isinstance(col, CaseNode):
                    row[col.alias or 'case'] = self._eval_value(col, group_rows[0])
                elif isinstance(col, _AliasedExpr):
                    row[col.alias or 'expr'] = self._eval_value(col.expr, group_rows[0])
                elif isinstance(col, FuncCall):
                    val = self._eval_func(col, group_rows)
                    out_name = col.alias or f'{col.name}({col.arg.name if col.arg else "*"})'
                    row[out_name] = val

            # HAVING
            if stmt.having is not None:
                if not self._eval_having(stmt.having, row, group_rows):
                    continue

            result.append(row)

        return result

    def _eval_having(self, expr: Any, row: dict, group_rows: list[dict]) -> bool:
        """Evaluate HAVING expression — needs access to both row and group for aggregates."""
        if isinstance(expr, BinOp):
            if expr.op in ('AND', 'OR'):
                left = self._eval_having(expr.left, row, group_rows)
                right = self._eval_having(expr.right, row, group_rows)
                return (left and right) if expr.op == 'AND' else (left or right)
            left = self._resolve_having_val(expr.left, row, group_rows)
            right = self._resolve_having_val(expr.right, row, group_rows)
            return self._compare(expr.op, left, right)
        return bool(self._resolve_having_val(expr, row, group_rows))

    def _resolve_having_val(self, expr: Any, row: dict, group_rows: list[dict]) -> Any:
        if isinstance(expr, FuncCall):
            return self._eval_func(expr, group_rows)
        if isinstance(expr, ColumnRef):
            name = expr.alias or expr.name
            if name in row:
                return row[name]
            return self._resolve_col(expr, row)
        if isinstance(expr, (int, float)):
            return expr
        if isinstance(expr, str):
            return expr
        if isinstance(expr, Param):
            return self._get_param(expr)
        if isinstance(expr, NamedParam):
            return self._get_named_param(expr)
        return expr

    def _eval_func(self, func: FuncCall, rows: list[dict]) -> Any:
        if func.name == 'COUNT':
            if func.arg is None:
                return len(rows)
            if func.distinct:
                vals = set()
                for r in rows:
                    v = self._resolve_col(func.arg, r)
                    if v is not None:
                        vals.add(v)
                return len(vals)
            return sum(1 for r in rows if self._resolve_col(func.arg, r) is not None)

        # For SUM, AVG, MIN, MAX — extract numeric values
        vals = []
        for r in rows:
            v = self._resolve_col(func.arg, r)
            if v is not None:
                vals.append(v)

        if func.distinct:
            vals = list(set(vals))

        if func.name == 'SUM':
            return sum(vals) if vals else 0
        if func.name == 'AVG':
            return sum(vals) / len(vals) if vals else None
        if func.name == 'MIN':
            return min(vals) if vals else None
        if func.name == 'MAX':
            return max(vals) if vals else None

        raise SQLError(f"Unknown function: {func.name}")

    def _resolve_col(self, col: ColumnRef | Any, row: dict) -> Any:
        if not isinstance(col, ColumnRef):
            return col
        if col.table:
            key = f'{col.table}.{col.name}'
            if key in row:
                return row[key]
            # nested document path: SELECT address.city → row['address']['city']
            val = _resolve(row, key)
            if val is not _MISSING:
                return val
        if col.name in row:
            return row[col.name]
        if '.' in col.name:
            val = _resolve(row, col.name)
            if val is not _MISSING:
                return val
        # Try without prefix
        for k, v in row.items():
            if k.endswith(f'.{col.name}'):
                return v
        return None

    def _exec_order_by(self, rows: list[dict], order_items: list) -> list[dict]:
        from .parser import OrderItem
        result = list(rows)
        for item in reversed(order_items):
            def make_key(item):
                def key_fn(row):
                    if isinstance(item.expr, FuncCall):
                        name = item.expr.alias or f'{item.expr.name}({item.expr.arg.name if item.expr.arg else "*"})'
                        val = row.get(name)
                    elif isinstance(item.expr, ColumnRef):
                        val = self._resolve_col(item.expr, row)
                    else:
                        val = None
                    return (val is None, val if val is not None else '')
                return key_fn

            result.sort(key=make_key(item), reverse=item.desc)
        return result

    # ── Expression evaluation ──

    def _eval_expr(self, expr: Any, row: dict) -> bool:
        if isinstance(expr, BinOp):
            return self._eval_binop(expr, row)
        if isinstance(expr, UnaryOp):
            if expr.op == 'NOT':
                return not self._eval_expr(expr.operand, row)
            if expr.op == 'EXISTS':
                if isinstance(expr.operand, SubQuery):
                    sub_rows = self._exec_select(expr.operand.select)
                    return len(sub_rows) > 0
        if isinstance(expr, bool):
            return expr
        # Single value: truthy check
        val = self._eval_value(expr, row)
        return bool(val)

    def _eval_binop(self, expr: BinOp, row: dict) -> bool:
        if expr.op == 'AND':
            return self._eval_expr(expr.left, row) and self._eval_expr(expr.right, row)
        if expr.op == 'OR':
            return self._eval_expr(expr.left, row) or self._eval_expr(expr.right, row)
        if expr.op in ('+', '-', '*', '/'):
            return bool(self._eval_value(expr, row))

        left = self._eval_value(expr.left, row)

        if expr.op == 'IS NULL':
            return left is None
        if expr.op == 'IS NOT NULL':
            return left is not None

        if expr.op == 'IN':
            right = self._eval_in_target(expr.right, row)
            return left in right
        if expr.op == 'LIKE':
            right = self._eval_value(expr.right, row)
            return self._like_match(str(left) if left is not None else '', str(right))
        if expr.op == 'BETWEEN':
            low_val = self._eval_value(expr.right[0], row)
            high_val = self._eval_value(expr.right[1], row)
            return low_val <= left <= high_val if left is not None else False

        right = self._eval_value(expr.right, row)
        return self._compare(expr.op, left, right)

    def _eval_value(self, expr: Any, row: dict) -> Any:
        if expr is None:
            return None
        if isinstance(expr, (int, float)):
            return expr
        if isinstance(expr, str):
            return expr
        if isinstance(expr, ColumnRef):
            return self._resolve_col(expr, row)
        if isinstance(expr, Param):
            return self._get_param(expr)
        if isinstance(expr, NamedParam):
            return self._get_named_param(expr)
        if isinstance(expr, FuncCall):
            return self._eval_func(expr, [row])
        if isinstance(expr, CaseNode):
            if expr.operand is None:
                # searched CASE
                for when_expr, then_expr in expr.whens:
                    if self._eval_expr(when_expr, row):
                        return self._eval_value(then_expr, row)
            else:
                operand_val = self._eval_value(expr.operand, row)
                for when_expr, then_expr in expr.whens:
                    try:
                        if self._eval_value(when_expr, row) == operand_val:
                            return self._eval_value(then_expr, row)
                    except TypeError:
                        continue
            if expr.else_val is not None:
                return self._eval_value(expr.else_val, row)
            return None
        if isinstance(expr, _AliasedExpr):
            return self._eval_value(expr.expr, row)
        if isinstance(expr, BinOp) and expr.op in ('+', '-', '*', '/'):
            left = self._eval_value(expr.left, row)
            right = self._eval_value(expr.right, row)
            if expr.op == '+':
                return left + right
            if expr.op == '-':
                return left - right
            if expr.op == '*':
                return left * right
            if right == 0:
                raise SQLError("division by zero")
            result = left / right
            # SQL-like: integer / integer stays float (documented dialect)
            return result
        if isinstance(expr, SubQuery):
            results = self._exec_select(expr.select)
            if results and len(results) == 1 and len(results[0]) == 1:
                return list(results[0].values())[0]
            return results
        return expr

    def _eval_in_target(self, target: Any, row: dict) -> list:
        if isinstance(target, ValueList):
            return [self._eval_value(v, row) for v in target.values]
        if isinstance(target, SubQuery):
            results = self._exec_select(target.select)
            # Flatten single-column results
            vals = []
            for r in results:
                values = list(r.values())
                if values:
                    vals.append(values[0])
            return vals
        return []

    def _compare(self, op: str, left: Any, right: Any) -> bool:
        try:
            if op == '=':
                return left == right
            if op in ('!=', '<>'):
                return left != right
            if op == '<':
                return left < right
            if op == '>':
                return left > right
            if op == '<=':
                return left <= right
            if op == '>=':
                return left >= right
        except TypeError:
            return False
        return False

    @staticmethod
    def _like_match(value: str, pattern: str) -> bool:
        # Convert SQL LIKE pattern to regex
        regex = '^'
        for ch in pattern:
            if ch == '%':
                regex += '.*'
            elif ch == '_':
                regex += '.'
            else:
                regex += re.escape(ch)
        regex += '$'
        return bool(re.match(regex, value, re.IGNORECASE))

    def _get_param(self, param: Param) -> Any:
        if param.index >= len(self.args):
            raise SQLError(f"Expected {param.index + 1} parameters, got {len(self.args)}")
        return self.args[param.index]

    def _get_named_param(self, param: NamedParam) -> Any:
        if param.name not in self.kwargs:
            raise SQLError(f"Missing named parameter: '{param.name}'")
        return self.kwargs[param.name]

    # ── EXPLAIN ──

    def _explain(self, stmt: Any) -> list[dict]:
        if isinstance(stmt, ExplainStmt):
            stmt = stmt.stmt

        if isinstance(stmt, SelectStmt):
            steps: list[dict] = []
            if stmt.table is None:
                steps.append({'operation': 'SCAN', 'table': None,
                              'index': None, 'type': 'constant row'})
            else:
                if stmt.table not in self.db._data:
                    raise SQLError(f"Unknown table: '{stmt.table}'")
                base = stmt.table_alias or stmt.table
                raw_eq = self._extract_equality(stmt.where, base)
                idx = self._find_index(stmt.table, set(raw_eq))
                steps.append({
                    'operation': 'SCAN',
                    'table': stmt.table,
                    'index': idx,
                    'type': 'index lookup' if idx else 'full scan',
                })
            for join in stmt.joins:
                steps.append({
                    'operation': 'JOIN',
                    'type': join.type,
                    'table': join.table,
                    'strategy': 'nested loop',
                })
            if stmt.where is not None:
                steps.append({'operation': 'FILTER', 'detail': 'WHERE'})
            if stmt.group_by:
                keys = [
                    (g.name if g.table is None else f'{g.table}.{g.name}')
                    for g in stmt.group_by if isinstance(g, ColumnRef)
                ]
                steps.append({'operation': 'GROUP BY', 'keys': keys})
            if stmt.having is not None:
                steps.append({'operation': 'HAVING'})
            if stmt.distinct:
                steps.append({'operation': 'DISTINCT'})
            if stmt.order_by:
                steps.append({
                    'operation': 'SORT',
                    'keys': [
                        {'expr': (o.expr.name if isinstance(o.expr, ColumnRef)
                                  else type(o.expr).__name__),
                         'desc': o.desc}
                        for o in stmt.order_by
                    ],
                })
            if stmt.offset:
                steps.append({'operation': 'OFFSET', 'value': stmt.offset})
            if stmt.limit is not None:
                steps.append({'operation': 'LIMIT', 'value': stmt.limit})
            if stmt.union is not None:
                steps.append({'operation': 'UNION', 'all': stmt.union_all})
            return steps

        if isinstance(stmt, InsertStmt):
            return [{'operation': 'INSERT', 'table': stmt.table}]

        if isinstance(stmt, UpdateStmt):
            if stmt.table not in self.db._data:
                raise SQLError(f"Unknown table: '{stmt.table}'")
            raw_eq = self._extract_equality(stmt.where, stmt.table)
            idx = self._find_index(stmt.table, set(raw_eq))
            return [{
                'operation': 'UPDATE',
                'table': stmt.table,
                'index': idx,
                'type': 'index lookup' if idx else 'full scan',
            }]

        if isinstance(stmt, DeleteStmt):
            if stmt.table not in self.db._data:
                raise SQLError(f"Unknown table: '{stmt.table}'")
            raw_eq = self._extract_equality(stmt.where, stmt.table)
            idx = self._find_index(stmt.table, set(raw_eq))
            return [{
                'operation': 'DELETE',
                'table': stmt.table,
                'index': idx,
                'type': 'index lookup' if idx else 'full scan',
            }]

        raise SQLError(f"Cannot explain statement: {type(stmt).__name__}")

    # ── INSERT ──

    def _exec_insert(self, stmt: InsertStmt) -> dict:
        table = stmt.table
        if table not in self.db._data:
            self.db._data[table] = []

        doc = {}
        for i, col in enumerate(stmt.columns):
            val = stmt.values[i]
            if isinstance(val, Param):
                val = self._get_param(val)
            elif isinstance(val, NamedParam):
                val = self._get_named_param(val)
            doc[col] = val

        col = self.db.collection(table)
        return col.insert(doc)

    # ── UPDATE ──

    def _exec_update(self, stmt: UpdateStmt) -> int:
        table = stmt.table
        if table not in self.db._data:
            raise SQLError(f"Unknown table: '{table}'")
        for col_name, _ in stmt.assignments:
            if col_name == '_id':
                raise SQLError("_id is immutable and cannot be updated")

        col = self.db.collection(table)
        base = table
        candidates = self._scan_docs(table, stmt.where, base)
        if candidates is None:
            candidates = self.db._data[table]

        count = 0
        for doc in candidates:
            row = dict(doc)
            if stmt.where is None or self._eval_expr(stmt.where, row):
                new_values = {}
                for col_name, expr in stmt.assignments:
                    new_values[col_name] = self._eval_value(expr, row)
                # hooks + schema validation + in-place commit
                col._apply_update(doc, new_values)
                count += 1

        if count > 0:
            col._rebuild_indexes()
            self.db._auto_save()
            self.db._invalidate_cache(table)
        return count

    # ── DELETE ──

    def _exec_delete(self, stmt: DeleteStmt) -> int:
        table = stmt.table
        if table not in self.db._data:
            raise SQLError(f"Unknown table: '{table}'")

        candidates = self._scan_docs(table, stmt.where, table)
        if candidates is None:
            candidates = self.db._data[table]

        to_remove = []
        for doc in candidates:
            row = dict(doc)
            if stmt.where is None or self._eval_expr(stmt.where, row):
                to_remove.append(doc)

        col = self.db.collection(table)
        for doc in to_remove:
            self.db._data[table].remove(doc)
            for idx in col._indexes.values():
                idx.remove(doc)

        if to_remove:
            self.db._auto_save()
            self.db._invalidate_cache(table)
        return len(to_remove)
