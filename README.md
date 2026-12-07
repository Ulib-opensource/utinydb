# UTinyDB

**Universal TinyDB** — base de donnees JSON a documents, zero dependance, ecrite en cinq langages.
Import/export **CSV RFC 4180** (spec `utdb-csv` v1) disponible dans les 5 implementations :
UTF-8 + CRLF, quoting minimal, header optionnel, inférence de types, préservation des `_id`,
options `delimiter` / `header` / `inferTypes` / `escapeFormulas` (anti CSV-injection OWASP) / `bom`,
import atomique (`-1` en cas d’erreur structurelle) et fixtures CSV binaires partagées
(`c/tests/fixtures/*.csv`).

| Langage | Dossier | Standard | Dependances |
|---|---|---|---|
| **Python** | [`python/`](python/) | Python >= 3.10 | aucune |
| **C** | [`c/`](c/) | C11 | [UList](https://github.com/Ulib-opensource/ulist), [UIO](https://github.com/Ulib-opensource/uio), [uprintf](https://github.com/Ulib-opensource/uprintf) |
| **C++** | [`cpp/`](cpp/) | C++17 | [Prism](https://github.com/Ulib-opensource/prism) (header-only) |
| **Java** | [`java/`](java/) | Java 17 | aucune (JRE ; `javac` ou ECJ embarqué) |
| **PHP** | [`php/`](php/) | PHP >= 8.1 | aucune (pas de Composer) |

```
utinydb/
├── python/     implementation Python (pip install utinydb)
├── c/          implementation C11   (libutinydb.a)
├── cpp/        implementation C++17 (libutinydb.a)
├── java/       implementation Java 17 (make test)
├── php/        implementation PHP 8.1 (make test)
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

### SQL dialect support (Python)

| SQL feature | Support |
|---|---|
| SELECT \*, columns, aliases, DISTINCT | oui |
| WHERE (= != < > <= >=), AND/OR/NOT | oui |
| Arithmetic + - \* /, parentheses, CASE WHEN | oui |
| IN, BETWEEN, LIKE, IS [NOT] NULL, EXISTS | oui |
| Parameters ? and :name (injection-safe) | oui |
| JOIN (inner) / LEFT JOIN (nested loop, as written) | oui |
| GROUP BY, HAVING, COUNT/SUM/AVG/MIN/MAX | oui |
| ORDER BY, LIMIT, OFFSET, UNION [ALL] | oui |
| Sub-queries (IN/EXISTS/scalar, non-correlated) | oui |
| INSERT / UPDATE / DELETE | oui |
| EXPLAIN + index-aware planner | oui |
| Nested columns address.city, dot-path updates | oui |
| Query cost limit (max_query_rows) | oui (opt-in) |
| RIGHT/FULL JOIN, window functions, CTE WITH | non |
| Correlated sub-queries, DDL | non |

Le détail complet (format fichier, migrations, sémantique des types,
concurrence) est dans [`python/README.md`](python/README.md).

## C / C++

Les dependances (ulist, uio, uprintf, prism) doivent etre des depots voisins :

```bash
make deps      # les clone a cote du depot
make test      # les cinq suites (715 tests)
```

```bash
cd c && make test && make demo      # C11 — 108 tests
cd c && make test-asan test-threaded bench   # + ASan, concurrence, bench
cd cpp && make test && make demo    # C++17 — 70 tests
cd cpp && make bench                # micro-benchmark (1k/10k docs)
cd java && make test && make demo   # Java 17 — 73 tests
cd java && make bench               # micro-benchmark
cd php  && make test && make demo   # PHP 8.1 — 73 tests
cd php  && make bench               # micro-benchmark
```

Le détail des API C (erreurs typées, moteur de requêtes avec opérateurs et
groupes DNF, tri/limite/projection, batch, options backup/read-only,
allocator, format `_meta`, ownership, complexité) est dans
[`c/README.md`](c/README.md). Côté C++ : politique d'erreurs, API const,
comparateurs/tri/limites, batch, backup, `compact()` et **limites d'usage**
dans [`cpp/README.md`](cpp/README.md).

## Garanties transversales (les 5 langages)

| | Python | C | C++ | Java | PHP |
|---|---|---|---|---|---|
| Écriture atomique (tmp + fsync + rename) | ✓ | ✓ | ✓ | ✓ | ✓ |
| Format versionné `_meta` (v1) | ✓ | ✓ | ✓ | ✓ | ✓ |
| Fichiers lisibles entre les 5 implémentations | ✓ | ✓ | ✓ | ✓ | ✓ |
| `_id` positif unique, protégé (insert ignore, update interdit) | ✓ | ✓ | ✓ | ✓ | ✓ |
| `_id` manquant réparé au chargement, doublon refusé | ✓ | ✓ | ✓ | ✓ | ✓ |
| Modèle de concurrence documenté | threads + `file_lock` optionnel | single-thread | single-thread | single-thread | single-thread |

* **C — codes d'erreur** : `utinydb_save/reload` retournent succès/échec,
  `utinydb_drop` dit si la collection existait, `utinydb_last_error()` +
  `utinydb_strerror()` donnent la raison (`UTinyDBErr`), `utinydb_open()`
  renvoie `NULL` sur fichier invalide/version trop récente.
* **Format fichier** : racine = tables (listes d'objets) + `_meta`
  (`version`, déclarations d'index). Voir `python/README.md`.
* **Concurrence** : Python sérialise les opérations avec un `RLock` et
  propose un verrou inter-processus `file_lock=True`. C est *single-thread*
  par défaut avec une option compile-time `-DUTINYDB_THREAD_SAFE` (mutex
  récursif POSIX, tests dédiés `make -C c test-threaded`). C++ et Java sont
  *single-thread* (aucun verrou). PHP est *single-thread* par nature
  (modèle requête). Aucune des cinq implémentations n'est multi-process
  par défaut (documenté).

## Historique

Les trois implementations vivaient dans trois depots separes (`utinydb`, `utinydb-c`, `utinydb-cpp`). Elles sont regroupees ici : les commits d'origine des trois depots sont conserves (`git log --graph`, et `git log --follow` dans chaque sous-dossier).

## Licence

MIT
