# UTinyDB

**Universal TinyDB** — base de données JSON à documents, zéro dépendance,
écrite en cinq langages. Même format de fichier, même vocabulaire d'API,
cinq implémentations interopérables.

Chaque dossier contient une **documentation complète** du langage
(quickstart, référence API intégrale, guide des fonctionnalités, modèle
d'erreurs, format fichier, tests) rédigée selon les conventions du
langage (docstrings Google/PEP 257, Doxygen, Javadoc, PHPDoc) :

| Langage | Dossier | Standard | Dépendances | Tests | Documentation |
|---|---|---|---|---|---|
| **Python** | [`python/`](python/) | Python ≥ 3.10 | aucune | 288 | [python/README.md](python/README.md) |
| **C** | [`c/`](c/) | C11 | [UList](https://github.com/Ulib-opensource/ulist), [UIO](https://github.com/Ulib-opensource/uio), [uprintf](https://github.com/Ulib-opensource/uprintf), [zlib](https://zlib.net) | 204 | [c/README.md](c/README.md) |
| **C++** | [`cpp/`](cpp/) | C++17 | [Prism](https://github.com/Ulib-opensource/prism) (header-only), [zlib](https://zlib.net) | 170 | [cpp/README.md](cpp/README.md) |
| **Java** | [`java/`](java/) | Java 17 | aucune (JRE ; `javac` ou ECJ embarqué) | 173 | [java/README.md](java/README.md) |
| **PHP** | [`php/`](php/) | PHP ≥ 8.1 | aucune (pas de Composer) | 174 | [php/README.md](php/README.md) |

**1009 tests** au total : `make test` à la racine lance les cinq suites.

```
utinydb/
├── python/     implementation Python (pip install utinydb)
├── c/          implementation C11    (libutinydb.a)
├── cpp/        implementation C++17  (libutinydb.a)
├── java/       implementation Java 17 (make test)
├── php/        implementation PHP 8.1 (make test)
└── Makefile    make test | make build | make deps | make clean
```

## Démarrage rapide

```bash
make deps      # clone ulist/uio/uprintf/prism à côté du dépôt
make test      # les cinq suites (1009 tests)
```

Par langage :

```bash
cd python && pip install -e . && pytest tests/ -q   # 288 tests
cd c     && make test && make demo                  # 204 tests
cd cpp   && make test && make demo                  # 170 tests
cd java  && make test && make demo                  # 173 tests
cd php   && make test && make demo                  # 174 tests
```

```python
from utinydb import UTinyDB, where

db = UTinyDB('data.json')
users = db['users']
users.insert({'name': 'Alice', 'age': 25, 'role': 'admin'})

users.find({'role': 'admin'})                                  # dict
users.find(where('age') >= 18, order_by='-age')                # fluent
```

> Le support SQL a été retiré de Python (et n'a jamais existé ailleurs) :
> UTinyDB est un magasin de documents, pas un SGBD relationnel. Pour des
> requêtes ad hoc complexes, utilisez **SQLite**.

## Fonctionnalités (les 5 langages, sauf mention)

| Fonctionnalité | Python | C | C++ | Java | PHP |
|---|---|---|---|---|---|
| CRUD + requêtes (égalité, opérateurs, DNF) | ✓ | ✓ | ✓ | ✓ | ✓ |
| Tri / limite / offset / projection | ✓ | ✓ | ✓ | ✓ | ✓ |
| Agrégats (min, max, avg, sum, count) | ✓ | ✓ | ✓ | ✓ | ✓ |
| `distinct` / `group_by` | ✓ | ✓ | ✓ | ✓ | ✓ |
| Persistance atomique (tmp + fsync + rename) | ✓ | ✓ | ✓ | ✓ | ✓ |
| Format versionné `_meta` (v1), fichiers interopérables | ✓ | ✓ | ✓ | ✓ | ✓ |
| Import/export **CSV RFC 4180** (`utdb-csv`) | ✓ | ✓ | ✓ | ✓ | ✓ |
| JSON Lines (`utdb-jsonl`) + import fichier entier | ✓ | ✓ | ✓ | ✓ | ✓ |
| Opérations atomiques (`ops.*` : increment, push…) | ✓ | ✓ | ✓ | ✓ | ✓ |
| Hooks avant/après (insert/update/delete) | ✓ | ✓ | ✓ | ✓ | ✓ |
| Cache de requêtes LRU (opt-in) | ✓ | ✓ | ✓ | ✓ | ✓ |
| Schéma (type, required, default, in, check) + FK légère | ✓ | ✓ | ✓ | ✓ | ✓ |
| **Index de champs (dont unique)**, persistés | ✓ | ✓ | ✓ | ✓ | ✓ |
| Transactions (snapshots + commit atomique) | ✓ | ✓ | ✓ | ✓ | ✓ |
| Migrations de format (`@migration`, `auto_migrate`) | ✓ | ✓ | ✓ | ✓ | ✓ |
| Stockages interchangeable + middlewares (gzip, chiffrement, cache) | ✓ | ✓ | ✓ | ✓ | ✓ |
| Verrou inter-processus (`file_lock`) | ✓ | ✓ | ✓ | ✓ | ✓ |
| Batch (différer l'auto-save) | ✓* | ✓ | ✓ | ✓ | ✓ |
| Concurrence | threads + `file_lock` optionnel | single-thread † | single-thread | single-thread | single-thread |

\* via transactions · † option compile-time `-DUTINYDB_THREAD_SAFE`

## Garanties transversales

| | Python | C | C++ | Java | PHP |
|---|---|---|---|---|---|
| Écriture atomique (tmp + fsync + rename) | ✓ | ✓ | ✓ | ✓ | ✓ |
| Format versionné `_meta` (v1) | ✓ | ✓ | ✓ | ✓ | ✓ |
| Fichiers lisibles entre les 5 implémentations | ✓ | ✓ | ✓ | ✓ | ✓ |
| `_id` positif unique, protégé (insert ignore, update interdit) | ✓ | ✓ | ✓ | ✓ | ✓ |
| `_id` manquant réparé au chargement, doublon refusé | ✓ | ✓ | ✓ | ✓ | ✓ |
| Modèle de concurrence documenté | threads + `file_lock` | single-thread † | single-thread | single-thread | single-thread |

* **Erreurs** : Python lève une hiérarchie `UTinyDBError` (détail dans
  [python/README.md](python/README.md)) ; C expose `utinydb_last_error()` +
  `utinydb_strerror()` (`UTinyDBErr`, `UTINYDB_ERR_CONSTRAINT` incluse) ;
  C++ lève `std::` + `ConstraintError`/`UniqueError` ; Java lève
  `IllegalArgumentException` + `ConstraintException` ; PHP lève
  `InvalidArgumentException` + `ConstraintError`. Les violations de
  contrainte (schéma, FK, unique) partagent la même sémantique partout.
* **Format fichier** : racine = tables (listes d'objets) + `_meta`
  (`version`, déclarations d'index). Voir [python/README.md](python/README.md).
* **Concurrence** : Python sérialise les opérations avec un `RLock` et
  propose un verrou inter-processus `file_lock=True`. C est *single-thread*
  par défaut avec une option compile-time `-DUTINYDB_THREAD_SAFE` (mutex
  récursif POSIX, tests dédiés `make -C c test-threaded`). C++, Java et PHP
  sont *single-thread* (aucun verrou ; PHP par nature — modèle requête).
  Aucune des cinq implémentations n'est multi-process par défaut (documenté).

## Historique

Les trois implémentations vivaient dans trois dépôts séparés
(`utinydb`, `utinydb-c`, `utinydb-cpp`). Elles sont regroupées ici : les
commits d'origine des trois dépôts sont conservés (`git log --graph`, et
`git log --follow` dans chaque sous-dossier).

## Licence

MIT
