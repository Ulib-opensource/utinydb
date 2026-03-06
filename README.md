# UTinyDB

**Universal TinyDB** — Base de donnees JSON avec support SQL, zero dependance.

UTinyDB est un remplacement de TinyDB qui garde la simplicite du fichier JSON lisible tout en ajoutant le support SQL, les jointures, les agregations, les transactions et les index.

## Installation

```bash
pip install utinydb
```

Ou depuis les sources :

```bash
git clone https://github.com/jojo8356/utinydb.git
cd utinydb
pip install -e .
```

## Demarrage rapide

```python
from utinydb import UTinyDB, where, ops

db = UTinyDB('data.json')
users = db['users']

# Insert
users.insert({'name': 'Alice', 'age': 25, 'role': 'admin'})
users.insert({'name': 'Bob', 'age': 30, 'role': 'user'})

# Find — 3 syntaxes

# Dict (simple)
admins = users.find({'role': 'admin'})

# Fluent (avance)
adults = users.find(where('age') >= 18, order_by='-age', limit=10)

# SQL (complexe)
results = db.sql("""
    SELECT role, COUNT(*) as count, AVG(age) as avg_age
    FROM users
    GROUP BY role
    ORDER BY count DESC
""")

db.close()
```

## Fonctionnalites

| Fonctionnalite | Statut |
|---|---|
| Stockage JSON lisible | OK |
| Zero dependance (stdlib uniquement) | OK |
| 3 syntaxes : dict `{}`, fluent `where()`, SQL | OK |
| CRUD complet (insert, find, update, delete) | OK |
| SQL SELECT avec WHERE, ORDER BY, LIMIT, OFFSET | OK |
| SQL JOIN / LEFT JOIN | OK |
| SQL GROUP BY, HAVING, agregats (COUNT, AVG, SUM, MIN, MAX) | OK |
| SQL sous-queries (IN, EXISTS) | OK |
| SQL UNION / UNION ALL | OK |
| SQL INSERT, UPDATE, DELETE | OK |
| SQL parametres positionnels `?` et nommes `:param` | OK |
| Operations atomiques (increment, push, pull, etc.) | OK |
| Index en memoire (simple, unique, composite) | OK |
| Transactions avec rollback | OK |
| Hooks / middleware (before/after) | OK |
| Types speciaux (datetime, bytes, set, Decimal) | OK |
| Import/export (JSON, CSV) | OK |
| Thread-safe (RLock) | OK |
| Python 3.10+ | OK |

## Syntaxes de query

### Dict (egalite simple)

```python
users.find({'role': 'admin'})
users.find({'role': 'admin', 'age': 25})  # AND implicite
users.find_one({'name': 'Alice'})
users.get(1)  # par _id
```

### Fluent (filtres avances)

```python
from utinydb import where

users.find(where('age') > 18)
users.find(where('name').contains('lic'))
users.find(where('name').startswith('A'))
users.find(where('role').is_in(['admin', 'mod']))
users.find(where('age').between(18, 65))
users.find(where('address.city') == 'Paris')  # dot notation
users.find((where('age') > 18) & (where('role') == 'admin'))  # AND
users.find((where('age') < 18) | (where('role') == 'admin'))  # OR
users.find(~(where('role') == 'banned'))  # NOT
```

### SQL

```python
db.sql("SELECT * FROM users WHERE age > 18 ORDER BY name")
db.sql("SELECT role, COUNT(*) as c FROM users GROUP BY role HAVING c > 5")
db.sql("""
    SELECT u.name, p.title
    FROM users u
    JOIN posts p ON p.author_id = u._id
    WHERE u.role = 'admin'
""")
db.sql("SELECT * FROM users WHERE _id IN (SELECT author_id FROM posts)")
db.sql("SELECT * FROM users WHERE age > ? AND role = ?", 18, 'admin')
```

## Tri, pagination, projection

```python
users.find({'role': 'admin'}, order_by='name')        # ASC
users.find({'role': 'admin'}, order_by='-age')         # DESC
users.find(where('age') > 18, limit=10, offset=20)
users.find({'role': 'admin'}, fields=['name', 'email'])
users.find({'role': 'admin'}, exclude=['password'])
```

## Update

```python
users.update({'name': 'Alice'}, {'age': 26})
users.update(where('age') > 30, {'role': 'senior'})
users.update_by_id(1, {'age': 26})
users.upsert({'email': 'a@mail.com'}, {'name': 'Alice', 'email': 'a@mail.com'})

# Operations atomiques
from utinydb import ops
users.update({'name': 'Alice'}, ops.increment('age', 1))
users.update({'name': 'Alice'}, ops.push('tags', 'verified'))
users.update({'name': 'Alice'}, [
    ops.increment('age', 1),
    ops.push('tags', 'veteran'),
    ops.remove_field('temp'),
])

# SQL
db.sql_exec("UPDATE users SET age = age + 1 WHERE name = ?", 'Alice')
```

## Delete

```python
users.delete({'name': 'Alice'})
users.delete(where('age') < 18)
users.delete_by_id(1)
users.clear()
db.drop('users')
db.sql_exec("DELETE FROM users WHERE age < ?", 18)
```

## Agregations

```python
users.count()
users.count(where('age') > 18)
users.exists({'email': 'a@mail.com'})
users.min('age')
users.max('age')
users.avg('age', {'role': 'admin'})
users.sum('score')
users.distinct('role')
users.group_by('role', count=True, avg='age')
```

## Index

```python
users.create_index('email')
users.create_unique_index('email')
users.create_index(['role', 'age'])  # composite
users.drop_index('email')
users.indexes()
```

## Transactions

```python
with db.transaction() as tx:
    tx['users'].update_by_id(1, {'post_count': 3})
    tx['posts'].insert({'title': 'New', 'author_id': 1})
    # commit auto en sortant du with
    # rollback auto si exception
```

## Hooks

```python
@users.before('insert')
def add_timestamp(doc):
    from datetime import datetime
    doc['created_at'] = datetime.now().isoformat()
    return doc

@users.before('insert')
def validate(doc):
    if 'name' not in doc:
        raise ValueError("name is required")
    return doc
```

## Types speciaux

```python
from datetime import datetime
from decimal import Decimal

users.insert({'name': 'Alice', 'created': datetime.now()})
users.insert({'name': 'Alice', 'avatar': b'\x89PNG...'})
users.insert({'name': 'Alice', 'tags': {'vip', 'premium'}})
users.insert({'item': 'A', 'price': Decimal('19.99')})
```

## Options

```python
db = UTinyDB('data.json',
    pretty=True,      # JSON indente (defaut: True)
    auto_save=True,    # sauvegarder apres chaque operation (defaut: True)
    backup=True,       # creer data.json.bak avant chaque ecriture
    encoding='utf-8',  # encodage (defaut: utf-8)
)

db = UTinyDB()  # en memoire (pas de fichier)

with UTinyDB('data.json') as db:
    ...
```

## Comparatif

| | TinyDB | UTinyDB | SQLite |
|---|---|---|---|
| Fichier JSON lisible | Oui | Oui | Non |
| Zero dependance | Oui | Oui | Oui |
| Query fluent | Oui | Oui | Non |
| Query dict | Non | Oui | Non |
| Query SQL | Non | **Oui** | Oui |
| JOIN | Non | **Oui** | Oui |
| GROUP BY / agregats | Non | **Oui** | Oui |
| Sous-queries | Non | **Oui** | Oui |
| Index | Non | **Oui** | Oui |
| Transactions | Non | **Oui** | Oui |
| Hooks | Non | **Oui** | Non |
| Schema flexible | Oui | Oui | Non |

## Tests

```bash
pip install pytest
pytest tests/ -v
```

161 tests couvrant CRUD, queries dict/fluent/SQL, JOIN, agregations, sous-queries, index, transactions, hooks, import/export, types speciaux.

## Licence

MIT
