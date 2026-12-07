"""SQL parser — tokenizer and AST builder.

Supports: SELECT, INSERT, UPDATE, DELETE with WHERE, JOIN, GROUP BY,
HAVING, ORDER BY, LIMIT, OFFSET, UNION, sub-queries, parameters.
"""

from __future__ import annotations

import re
from dataclasses import dataclass, field
from typing import Any

# SQLError lives in the shared error hierarchy (utinydb.errors) so callers can
# catch UTinyDBError uniformly. Re-exported here for backward compatibility.
from ..errors import SQLError

__all__ = ['SQLError', 'parse_sql', 'tokenize', 'Parser']


# ── Token types ──

TOK_WORD = 'WORD'
TOK_NUM = 'NUMBER'
TOK_STR = 'STRING'
TOK_OP = 'OP'
TOK_PAREN_L = '('
TOK_PAREN_R = ')'
TOK_COMMA = ','
TOK_DOT = '.'
TOK_STAR = '*'
TOK_PARAM = '?'
TOK_NAMED_PARAM = 'NAMED_PARAM'
TOK_EOF = 'EOF'

_KEYWORDS = {
    'SELECT', 'FROM', 'WHERE', 'AND', 'OR', 'NOT', 'IN', 'BETWEEN',
    'LIKE', 'IS', 'NULL', 'ORDER', 'BY', 'ASC', 'DESC', 'LIMIT',
    'OFFSET', 'JOIN', 'LEFT', 'ON', 'AS', 'GROUP', 'HAVING',
    'INSERT', 'INTO', 'VALUES', 'UPDATE', 'SET', 'DELETE',
    'COUNT', 'SUM', 'AVG', 'MIN', 'MAX', 'DISTINCT',
    'UNION', 'ALL', 'EXISTS',
    'CASE', 'WHEN', 'THEN', 'ELSE', 'END', 'EXPLAIN',
}

_OP_CHARS = {'=', '!', '<', '>', '+', '-'}


@dataclass
class Token:
    type: str
    value: Any
    pos: int = 0


def tokenize(sql: str) -> list[Token]:
    tokens: list[Token] = []
    i = 0
    n = len(sql)

    while i < n:
        # skip whitespace
        if sql[i].isspace():
            i += 1
            continue

        # single-line comment
        if sql[i:i+2] == '--':
            while i < n and sql[i] != '\n':
                i += 1
            continue

        # string literal
        if sql[i] in ("'", '"'):
            quote = sql[i]
            i += 1
            start = i
            value = []
            while i < n and sql[i] != quote:
                if sql[i] == '\\':
                    i += 1
                    if i < n:
                        value.append(sql[i])
                else:
                    value.append(sql[i])
                i += 1
            if i >= n:
                raise SQLError(f"Unterminated string starting at position {start - 1}")
            i += 1  # skip closing quote
            tokens.append(Token(TOK_STR, ''.join(value), start - 1))
            continue

        # named parameter :name
        if sql[i] == ':' and i + 1 < n and sql[i+1].isalpha():
            start = i
            i += 1
            while i < n and (sql[i].isalnum() or sql[i] == '_'):
                i += 1
            tokens.append(Token(TOK_NAMED_PARAM, sql[start+1:i], start))
            continue

        # number
        if sql[i].isdigit() or (sql[i] == '-' and i + 1 < n and sql[i+1].isdigit() and
                                 (not tokens or tokens[-1].type in (TOK_OP, TOK_PAREN_L, TOK_COMMA, TOK_PARAM))):
            start = i
            if sql[i] == '-':
                i += 1
            while i < n and (sql[i].isdigit() or sql[i] == '.'):
                i += 1
            val_str = sql[start:i]
            val = float(val_str) if '.' in val_str else int(val_str)
            tokens.append(Token(TOK_NUM, val, start))
            continue

        # word / keyword
        if sql[i].isalpha() or sql[i] == '_':
            start = i
            while i < n and (sql[i].isalnum() or sql[i] == '_'):
                i += 1
            word = sql[start:i]
            tokens.append(Token(TOK_WORD, word, start))
            continue

        # operators
        if sql[i:i+2] == '<>' or sql[i:i+2] == '!=' or sql[i:i+2] == '>=' or sql[i:i+2] == '<=':
            tokens.append(Token(TOK_OP, sql[i:i+2], i))
            i += 2
            continue

        if sql[i] in ('=', '<', '>', '+', '-', '/'):
            tokens.append(Token(TOK_OP, sql[i], i))
            i += 1
            continue

        # single chars
        ch_map = {'(': TOK_PAREN_L, ')': TOK_PAREN_R, ',': TOK_COMMA,
                   '.': TOK_DOT, '*': TOK_STAR, '?': TOK_PARAM}
        if sql[i] in ch_map:
            tokens.append(Token(ch_map[sql[i]], sql[i], i))
            i += 1
            continue

        # semicolon — ignore
        if sql[i] == ';':
            i += 1
            continue

        raise SQLError(f"Unexpected character '{sql[i]}' at position {i}")

    tokens.append(Token(TOK_EOF, None, i))
    return tokens


# ── AST nodes ──

@dataclass
class ColumnRef:
    table: str | None = None
    name: str = '*'
    alias: str | None = None

@dataclass
class FuncCall:
    name: str  # COUNT, SUM, AVG, MIN, MAX
    arg: ColumnRef | str | None = None  # None for COUNT(*)
    distinct: bool = False
    alias: str | None = None

@dataclass
class SubQuery:
    select: SelectStmt | None = None

@dataclass
class BinOp:
    op: str
    left: Any = None
    right: Any = None

@dataclass
class UnaryOp:
    op: str  # NOT
    operand: Any = None

@dataclass
class ValueList:
    values: list = field(default_factory=list)

@dataclass
class Param:
    index: int = 0

@dataclass
class NamedParam:
    name: str = ''

@dataclass
class CaseNode:
    """CASE WHEN ... THEN ... [ELSE ...] END (or simple CASE with operand)."""
    operand: Any = None
    whens: list = field(default_factory=list)  # list of (when_expr, then_expr)
    else_val: Any = None
    alias: str | None = None


@dataclass
class JoinClause:
    type: str = 'JOIN'  # JOIN or LEFT JOIN
    table: str = ''
    alias: str | None = None
    on: Any = None

@dataclass
class OrderItem:
    expr: Any = None
    desc: bool = False

@dataclass
class SelectStmt:
    columns: list = field(default_factory=list)  # ColumnRef, FuncCall, or '*'
    distinct: bool = False
    table: str | None = None
    table_alias: str | None = None
    joins: list[JoinClause] = field(default_factory=list)
    where: Any = None
    group_by: list = field(default_factory=list)
    having: Any = None
    order_by: list[OrderItem] = field(default_factory=list)
    limit: int | None = None
    offset: int | None = None
    union: SelectStmt | None = None
    union_all: bool = False

@dataclass
class InsertStmt:
    table: str = ''
    columns: list[str] = field(default_factory=list)
    values: list = field(default_factory=list)

@dataclass
class UpdateStmt:
    table: str = ''
    assignments: list = field(default_factory=list)  # list of (col, expr)
    where: Any = None

@dataclass
class DeleteStmt:
    table: str = ''
    where: Any = None


@dataclass
class _AliasedExpr:
    """Arithmetic select expression with an alias."""
    expr: Any = None
    alias: str | None = None


@dataclass
class ExplainStmt:
    """EXPLAIN <statement> — returns the plan without executing."""
    stmt: Any = None


# ── Parser ──

class Parser:
    def __init__(self, tokens: list[Token]):
        self.tokens = tokens
        self.pos = 0
        self.param_index = 0

    def peek(self) -> Token:
        return self.tokens[self.pos]

    def advance(self) -> Token:
        tok = self.tokens[self.pos]
        self.pos += 1
        return tok

    def expect(self, type_: str, value: Any = None) -> Token:
        tok = self.peek()
        if tok.type == TOK_WORD and type_ == TOK_WORD and value is not None:
            if tok.value.upper() != value.upper():
                raise SQLError(f"Expected '{value}' but got '{tok.value}' at position {tok.pos}")
        elif tok.type != type_:
            raise SQLError(f"Expected {type_} but got {tok.type} ('{tok.value}') at position {tok.pos}")
        return self.advance()

    def match_word(self, *words: str) -> Token | None:
        tok = self.peek()
        if tok.type == TOK_WORD and tok.value.upper() in [w.upper() for w in words]:
            return self.advance()
        return None

    def is_word(self, *words: str) -> bool:
        tok = self.peek()
        return tok.type == TOK_WORD and tok.value.upper() in [w.upper() for w in words]

    def parse(self) -> SelectStmt | InsertStmt | UpdateStmt | DeleteStmt | ExplainStmt:
        tok = self.peek()
        if tok.type == TOK_WORD:
            w = tok.value.upper()
            if w == 'EXPLAIN':
                self.advance()
                return ExplainStmt(stmt=self.parse())
            if w == 'SELECT':
                stmt = self.parse_select()
                return stmt
            elif w == 'INSERT':
                return self.parse_insert()
            elif w == 'UPDATE':
                return self.parse_update()
            elif w == 'DELETE':
                return self.parse_delete()
        raise SQLError(f"SQL syntax error near '{tok.value}': expected SELECT, INSERT, UPDATE, DELETE")

    # ── SELECT ──

    def parse_select(self) -> SelectStmt:
        self.expect(TOK_WORD, 'SELECT')
        stmt = SelectStmt()

        # DISTINCT
        if self.match_word('DISTINCT'):
            stmt.distinct = True

        # columns
        stmt.columns = self.parse_select_columns()

        # FROM
        if self.match_word('FROM'):
            stmt.table, stmt.table_alias = self.parse_table_ref()

            # JOINs
            while self.is_word('JOIN', 'LEFT'):
                stmt.joins.append(self.parse_join())

        # WHERE
        if self.match_word('WHERE'):
            stmt.where = self.parse_expr()

        # GROUP BY
        if self.is_word('GROUP'):
            self.advance()
            self.expect(TOK_WORD, 'BY')
            stmt.group_by = self.parse_group_by_list()

        # HAVING
        if self.match_word('HAVING'):
            stmt.having = self.parse_expr()

        # ORDER BY
        if self.is_word('ORDER'):
            self.advance()
            self.expect(TOK_WORD, 'BY')
            stmt.order_by = self.parse_order_by_list()

        # LIMIT
        if self.match_word('LIMIT'):
            tok = self.expect(TOK_NUM)
            stmt.limit = int(tok.value)

        # OFFSET
        if self.match_word('OFFSET'):
            tok = self.expect(TOK_NUM)
            stmt.offset = int(tok.value)

        # UNION
        if self.is_word('UNION'):
            self.advance()
            union_all = bool(self.match_word('ALL'))
            stmt.union = self.parse_select()
            stmt.union_all = union_all

        return stmt

    def parse_select_columns(self) -> list:
        cols = []
        cols.append(self.parse_select_column())
        while self.peek().type == TOK_COMMA:
            self.advance()
            cols.append(self.parse_select_column())
        return cols

    def parse_select_column(self) -> ColumnRef | FuncCall | CaseNode | Any:
        tok = self.peek()

        # COUNT / SUM / AVG / MIN / MAX
        if tok.type == TOK_WORD and tok.value.upper() in ('COUNT', 'SUM', 'AVG', 'MIN', 'MAX'):
            return self.parse_func_call()

        # CASE WHEN ... END
        if tok.type == TOK_WORD and tok.value.upper() == 'CASE':
            node = self.parse_case()
            node.alias = self._parse_optional_alias()
            return node

        # *
        if tok.type == TOK_STAR:
            self.advance()
            alias = None
            if self.match_word('AS'):
                alias = self.advance().value
            return ColumnRef(name='*', alias=alias)

        # unknown function call → clean error
        if tok.type == TOK_WORD and self.tokens[self.pos + 1].type == TOK_PAREN_L:
            raise SQLError(
                f"Unknown function '{tok.value}' at position {tok.pos}"
            )

        # arithmetic / column expression (age * 2, a + b, t.col, col)
        expr = self.parse_add()
        if isinstance(expr, ColumnRef) and expr.alias is None:
            expr.alias = self._parse_optional_alias(require_as=True)
        elif not isinstance(expr, ColumnRef):
            # arithmetic result — alias optional (AS or bare non-keyword word)
            alias = self._parse_optional_alias()
            if alias is not None:
                if isinstance(expr, CaseNode):
                    expr.alias = alias
                else:
                    # wrap plain arithmetic with an alias via a tiny marker
                    expr = _AliasedExpr(expr=expr, alias=alias)
        return expr

    _CLAUSE_KEYWORDS = (
        'FROM', 'WHERE', 'GROUP', 'HAVING', 'ORDER', 'LIMIT', 'OFFSET',
        'UNION', 'JOIN', 'LEFT', 'ON', 'AND', 'OR', 'NOT', 'AS',
    )

    def _parse_optional_alias(self, require_as: bool = False) -> str | None:
        if self.match_word('AS'):
            return self.advance().value
        if require_as:
            return None
        tok = self.peek()
        if tok.type == TOK_WORD and not self.is_word(*self._CLAUSE_KEYWORDS):
            return self.advance().value
        return None

    def parse_case(self) -> CaseNode:
        self.expect(TOK_WORD, 'CASE')
        operand = None
        if not self.is_word('WHEN'):
            operand = self.parse_add()
        whens = []
        while self.is_word('WHEN'):
            self.advance()
            when_expr = self.parse_expr()
            self.expect(TOK_WORD, 'THEN')
            then_expr = self.parse_expr()
            whens.append((when_expr, then_expr))
        if not whens:
            raise SQLError("CASE requires at least one WHEN branch")
        else_val = None
        if self.match_word('ELSE'):
            else_val = self.parse_expr()
        self.expect(TOK_WORD, 'END')
        return CaseNode(operand=operand, whens=whens, else_val=else_val)

    def parse_func_call(self) -> FuncCall:
        name = self.advance().value.upper()
        self.expect(TOK_PAREN_L)
        distinct = False
        if self.match_word('DISTINCT'):
            distinct = True

        if self.peek().type == TOK_STAR:
            self.advance()
            arg = None
        elif self.peek().type == TOK_WORD:
            col_name = self.advance().value
            if self.peek().type == TOK_DOT:
                self.advance()
                col_name2 = self.advance().value
                arg = ColumnRef(table=col_name, name=col_name2)
            else:
                arg = ColumnRef(name=col_name)
        else:
            arg = None

        self.expect(TOK_PAREN_R)
        alias = None
        if self.match_word('AS'):
            alias = self.advance().value
        elif self.peek().type == TOK_WORD and not self.is_word(
            'FROM', 'WHERE', 'GROUP', 'HAVING', 'ORDER', 'LIMIT', 'OFFSET',
            'UNION', 'JOIN', 'LEFT', 'ON', 'AND', 'OR', 'NOT',
        ):
            alias = self.advance().value
        return FuncCall(name=name, arg=arg, distinct=distinct, alias=alias)

    def parse_table_ref(self) -> tuple[str, str | None]:
        name = self.expect(TOK_WORD).value
        alias = None
        if self.peek().type == TOK_WORD and not self.is_word(
            'WHERE', 'JOIN', 'LEFT', 'GROUP', 'ORDER', 'LIMIT', 'OFFSET',
            'HAVING', 'UNION', 'ON', 'SET',
        ):
            alias = self.advance().value
        return name, alias

    def parse_join(self) -> JoinClause:
        join_type = 'JOIN'
        if self.match_word('LEFT'):
            join_type = 'LEFT JOIN'
            self.expect(TOK_WORD, 'JOIN')
        else:
            self.expect(TOK_WORD, 'JOIN')

        table, alias = self.parse_table_ref()
        self.expect(TOK_WORD, 'ON')
        on = self.parse_expr()
        return JoinClause(type=join_type, table=table, alias=alias, on=on)

    def parse_group_by_list(self) -> list:
        cols = []
        cols.append(self.parse_column_ref_simple())
        while self.peek().type == TOK_COMMA:
            self.advance()
            cols.append(self.parse_column_ref_simple())
        return cols

    def parse_column_ref_simple(self) -> ColumnRef:
        name1 = self.expect(TOK_WORD).value
        if self.peek().type == TOK_DOT:
            self.advance()
            name2 = self.expect(TOK_WORD).value
            return ColumnRef(table=name1, name=name2)
        return ColumnRef(name=name1)

    def parse_order_by_list(self) -> list[OrderItem]:
        items = []
        items.append(self.parse_order_item())
        while self.peek().type == TOK_COMMA:
            self.advance()
            items.append(self.parse_order_item())
        return items

    def parse_order_item(self) -> OrderItem:
        # Could be a column ref or a func call
        tok = self.peek()
        if tok.type == TOK_WORD and tok.value.upper() in ('COUNT', 'SUM', 'AVG', 'MIN', 'MAX'):
            expr = self.parse_func_call()
        else:
            expr = self.parse_column_ref_simple()
        desc = False
        if self.match_word('DESC'):
            desc = True
        elif self.match_word('ASC'):
            desc = False
        return OrderItem(expr=expr, desc=desc)

    # ── INSERT ──

    def parse_insert(self) -> InsertStmt:
        self.expect(TOK_WORD, 'INSERT')
        self.expect(TOK_WORD, 'INTO')
        table = self.expect(TOK_WORD).value

        # columns
        columns = []
        if self.peek().type == TOK_PAREN_L:
            self.advance()
            columns.append(self.expect(TOK_WORD).value)
            while self.peek().type == TOK_COMMA:
                self.advance()
                columns.append(self.expect(TOK_WORD).value)
            self.expect(TOK_PAREN_R)

        self.expect(TOK_WORD, 'VALUES')
        self.expect(TOK_PAREN_L)
        values = []
        values.append(self.parse_value())
        while self.peek().type == TOK_COMMA:
            self.advance()
            values.append(self.parse_value())
        self.expect(TOK_PAREN_R)

        return InsertStmt(table=table, columns=columns, values=values)

    def parse_value(self) -> Any:
        tok = self.peek()
        if tok.type == TOK_STR:
            self.advance()
            return tok.value
        if tok.type == TOK_NUM:
            self.advance()
            return tok.value
        if tok.type == TOK_PARAM:
            self.advance()
            p = Param(self.param_index)
            self.param_index += 1
            return p
        if tok.type == TOK_NAMED_PARAM:
            self.advance()
            return NamedParam(tok.value)
        if tok.type == TOK_WORD and tok.value.upper() == 'NULL':
            self.advance()
            return None
        raise SQLError(f"Expected value, got '{tok.value}' at position {tok.pos}")

    # ── UPDATE ──

    def parse_update(self) -> UpdateStmt:
        self.expect(TOK_WORD, 'UPDATE')
        table = self.expect(TOK_WORD).value
        self.expect(TOK_WORD, 'SET')

        assignments = []
        assignments.append(self.parse_assignment())
        while self.peek().type == TOK_COMMA:
            self.advance()
            assignments.append(self.parse_assignment())

        where = None
        if self.match_word('WHERE'):
            where = self.parse_expr()

        return UpdateStmt(table=table, assignments=assignments, where=where)

    def parse_assignment(self) -> tuple:
        # dotted path: address.city = ?
        parts = [self.expect(TOK_WORD).value]
        while self.peek().type == TOK_DOT:
            self.advance()
            parts.append(self.expect(TOK_WORD).value)
        self.expect(TOK_OP, '=')
        expr = self.parse_arith_expr()
        return ('.'.join(parts), expr)

    def parse_arith_expr(self) -> Any:
        return self.parse_add()

    def parse_arith_atom(self) -> Any:
        tok = self.peek()
        if tok.type == TOK_NUM:
            self.advance()
            return tok.value
        if tok.type == TOK_STR:
            self.advance()
            return tok.value
        if tok.type == TOK_PARAM:
            self.advance()
            p = Param(self.param_index)
            self.param_index += 1
            return p
        if tok.type == TOK_NAMED_PARAM:
            self.advance()
            return NamedParam(tok.value)
        if tok.type == TOK_WORD:
            if tok.value.upper() == 'NULL':
                self.advance()
                return None
            name = self.advance().value
            if self.peek().type == TOK_DOT:
                self.advance()
                name2 = self.advance().value
                return ColumnRef(table=name, name=name2)
            return ColumnRef(name=name)
        raise SQLError(f"Expected expression, got '{tok.value}' at position {tok.pos}")

    # ── DELETE ──

    def parse_delete(self) -> DeleteStmt:
        self.expect(TOK_WORD, 'DELETE')
        self.expect(TOK_WORD, 'FROM')
        table = self.expect(TOK_WORD).value

        where = None
        if self.match_word('WHERE'):
            where = self.parse_expr()

        return DeleteStmt(table=table, where=where)

    # ── Expression parser (WHERE / HAVING / ON) ──

    def parse_expr(self) -> Any:
        return self.parse_or()

    def parse_or(self) -> Any:
        left = self.parse_and()
        while self.is_word('OR'):
            self.advance()
            right = self.parse_and()
            left = BinOp(op='OR', left=left, right=right)
        return left

    def parse_and(self) -> Any:
        left = self.parse_not()
        while self.is_word('AND'):
            self.advance()
            right = self.parse_not()
            left = BinOp(op='AND', left=left, right=right)
        return left

    def parse_not(self) -> Any:
        if self.is_word('NOT'):
            self.advance()
            operand = self.parse_not()
            return UnaryOp(op='NOT', operand=operand)
        return self.parse_comparison()

    def parse_comparison(self) -> Any:
        # EXISTS (subquery)
        if self.is_word('EXISTS'):
            self.advance()
            self.expect(TOK_PAREN_L)
            sub = self.parse_select()
            self.expect(TOK_PAREN_R)
            return UnaryOp(op='EXISTS', operand=SubQuery(select=sub))

        left = self.parse_add()

        tok = self.peek()

        # IS NULL / IS NOT NULL
        if self.is_word('IS'):
            self.advance()
            if self.match_word('NOT'):
                self.expect(TOK_WORD, 'NULL')
                return BinOp(op='IS NOT NULL', left=left)
            self.expect(TOK_WORD, 'NULL')
            return BinOp(op='IS NULL', left=left)

        # NOT IN / NOT LIKE / NOT BETWEEN
        if self.is_word('NOT'):
            self.advance()
            if self.is_word('IN'):
                self.advance()
                right = self.parse_in_list()
                return UnaryOp(op='NOT', operand=BinOp(op='IN', left=left, right=right))
            if self.is_word('LIKE'):
                self.advance()
                right = self.parse_add()
                return UnaryOp(op='NOT', operand=BinOp(op='LIKE', left=left, right=right))
            if self.is_word('BETWEEN'):
                self.advance()
                low = self.parse_add()
                self.expect(TOK_WORD, 'AND')
                high = self.parse_add()
                return UnaryOp(op='NOT', operand=BinOp(op='BETWEEN', left=left, right=(low, high)))

        # IN
        if self.is_word('IN'):
            self.advance()
            right = self.parse_in_list()
            return BinOp(op='IN', left=left, right=right)

        # LIKE
        if self.is_word('LIKE'):
            self.advance()
            right = self.parse_add()
            return BinOp(op='LIKE', left=left, right=right)

        # BETWEEN
        if self.is_word('BETWEEN'):
            self.advance()
            low = self.parse_add()
            self.expect(TOK_WORD, 'AND')
            high = self.parse_add()
            return BinOp(op='BETWEEN', left=left, right=(low, high))

        # Comparison operators
        if tok.type == TOK_OP and tok.value in ('=', '!=', '<>', '<', '>', '<=', '>='):
            op = self.advance().value
            if op == '<>':
                op = '!='
            right = self.parse_add()
            return BinOp(op=op, left=left, right=right)

        return left

    def parse_in_list(self) -> ValueList | SubQuery:
        self.expect(TOK_PAREN_L)
        # Check if it's a subquery
        if self.is_word('SELECT'):
            sub = self.parse_select()
            self.expect(TOK_PAREN_R)
            return SubQuery(select=sub)
        # Value list
        values = []
        values.append(self.parse_value())
        while self.peek().type == TOK_COMMA:
            self.advance()
            values.append(self.parse_value())
        self.expect(TOK_PAREN_R)
        return ValueList(values=values)

    def parse_add(self) -> Any:
        left = self.parse_mul()
        while self.peek().type == TOK_OP and self.peek().value in ('+', '-'):
            op = self.advance().value
            right = self.parse_mul()
            left = BinOp(op=op, left=left, right=right)
        return left

    def parse_mul(self) -> Any:
        left = self.parse_atom()
        while True:
            tok = self.peek()
            if tok.type == TOK_STAR:
                self.advance()
                op = '*'
            elif tok.type == TOK_OP and tok.value in ('*', '/'):
                self.advance()
                op = tok.value
            else:
                break
            right = self.parse_atom()
            left = BinOp(op=op, left=left, right=right)
        return left

    def parse_atom(self) -> Any:
        tok = self.peek()

        # CASE WHEN ... END
        if tok.type == TOK_WORD and tok.value.upper() == 'CASE':
            return self.parse_case()

        # Parenthesized expression
        if tok.type == TOK_PAREN_L:
            self.advance()
            # Check for subquery
            if self.is_word('SELECT'):
                sub = self.parse_select()
                self.expect(TOK_PAREN_R)
                return SubQuery(select=sub)
            expr = self.parse_expr()
            self.expect(TOK_PAREN_R)
            return expr

        # Number
        if tok.type == TOK_NUM:
            self.advance()
            return tok.value

        # String
        if tok.type == TOK_STR:
            self.advance()
            return tok.value

        # Parameter ?
        if tok.type == TOK_PARAM:
            self.advance()
            p = Param(self.param_index)
            self.param_index += 1
            return p

        # Named parameter :name
        if tok.type == TOK_NAMED_PARAM:
            self.advance()
            return NamedParam(tok.value)

        # NULL
        if tok.type == TOK_WORD and tok.value.upper() == 'NULL':
            self.advance()
            return None

        # Aggregate function
        if tok.type == TOK_WORD and tok.value.upper() in ('COUNT', 'SUM', 'AVG', 'MIN', 'MAX'):
            return self.parse_func_call()

        # EXISTS
        if tok.type == TOK_WORD and tok.value.upper() == 'EXISTS':
            self.advance()
            self.expect(TOK_PAREN_L)
            sub = self.parse_select()
            self.expect(TOK_PAREN_R)
            return UnaryOp(op='EXISTS', operand=SubQuery(select=sub))

        # Word (column ref, possibly table.column)
        if tok.type == TOK_WORD:
            name = self.advance().value
            if self.peek().type == TOK_DOT:
                self.advance()
                if self.peek().type == TOK_STAR:
                    self.advance()
                    return ColumnRef(table=name, name='*')
                name2 = self.advance().value
                return ColumnRef(table=name, name=name2)
            return ColumnRef(name=name)

        # Star
        if tok.type == TOK_STAR:
            self.advance()
            return ColumnRef(name='*')

        raise SQLError(f"Unexpected token '{tok.value}' at position {tok.pos}")


def parse_sql(sql: str) -> SelectStmt | InsertStmt | UpdateStmt | DeleteStmt | ExplainStmt:
    tokens = tokenize(sql)
    parser = Parser(tokens)
    return parser.parse()
