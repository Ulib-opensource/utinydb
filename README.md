# UTinyDB

**Universal TinyDB** — base de donnees JSON a documents, zero dependance, ecrite en trois langages.

| Langage | Dossier | Standard | Dependances |
|---|---|---|---|
| **Python** | [`python/`](python/) | Python >= 3.10 | aucune |
| **C** | [`c/`](c/) | C11 | [UList](https://github.com/Ulib-opensource/ulist), [UIO](https://github.com/Ulib-opensource/uio), [uprintf](https://github.com/Ulib-opensource/uprintf) |
| **C++** | [`cpp/`](cpp/) | C++17 | [Prism](https://github.com/Ulib-opensource/prism) (header-only) |

```
utinydb/
├── python/     implementation Python (pip install utinydb)
├── c/          implementation C11   (libutinydb.a)
├── cpp/        implementation C++17 (libutinydb.a)
└── Makefile    make test | make build | make deps | make clean
```

## Python

```bash
pip install utinydb
```

Depuis les sources :

```bash
cd python && pip install -e . && pytest tests/ -v
```

```python
from utinydb import UTinyDB, where

db = UTinyDB('data.json')
users = db['users']
users.insert({'name': 'Alice', 'age': 25, 'role': 'admin'})

users.find({'role': 'admin'})                                  # dict
users.find(where('age') >= 18, order_by='-age')                # fluent
users.query("SELECT name FROM users WHERE age > 20")           # SQL
```

## C / C++

Les dependances (ulist, uio, uprintf, prism) doivent etre des depots voisins :

```bash
make deps      # les clone a cote du depot
make test      # les trois suites
```

```bash
cd c && make test && make demo      # C11
cd cpp && make test && make demo    # C++17
```

## Historique

Les trois implementations vivaient dans trois depots separes (`utinydb`, `utinydb-c`, `utinydb-cpp`). Elles sont regroupees ici : les commits d'origine des trois depots sont conserves (`git log --graph`, et `git log --follow` dans chaque sous-dossier).

## Licence

MIT
