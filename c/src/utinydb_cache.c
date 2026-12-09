/*
 * utinydb_cache.c — optional query result cache (python QueryCache
 * parity).
 *
 * Entries borrow document pointers from the collection (the C API
 * returns live handles from ucol_find anyway) and are dropped on
 * every mutation of the affected collection — a cached list is
 * therefore always exactly what a fresh find would return.
 *
 * Only ucol_find() with a document condition is cached; ucol_query()
 * takes the UQuery builder (python's fluent Query is never cached
 * either) and find-all (NULL condition) mirrors python's non-dict
 * condition: not cached.
 */

#include "utinydb.h"
#include "utinydb_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char   *key;      /* "collection\x1fjson(condition)"          */
    UDoc  **refs;     /* borrowed pointers into the collection    */
    size_t  n;
} UCacheEntry;

typedef struct {
    int           enabled;
    int           max_size;
    long          hits;
    long          misses;
    UCacheEntry  *entries;    /* LRU order: [0] = oldest          */
    size_t        count;
    size_t        capacity;
} UQueryCache;

/* ------------------------------------------------------------ */

static UQueryCache *cache_of(const UTinyDB *db)
{
    return db ? (UQueryCache *)db->query_cache : NULL;
}

static char *make_key(const char *collection, const UDoc *cond)
{
    char *json = utinydb__json_write_doc(cond);
    if (!json) return NULL;
    size_t clen = strlen(collection);
    size_t jlen = strlen(json);
    char *key = (char *)utdb__malloc(clen + 1 + jlen + 1);
    if (key) {
        memcpy(key, collection, clen);
        key[clen] = '\x1f';
        memcpy(key + clen + 1, json, jlen + 1);
    }
    utdb__free(json);
    return key;
}

static void entry_clear(UCacheEntry *e)
{
    utdb__free(e->key);
    utdb__free(e->refs);
    e->key = NULL;
    e->refs = NULL;
    e->n = 0;
}

static void cache_drop_at(UQueryCache *c, size_t i)
{
    entry_clear(&c->entries[i]);
    memmove(&c->entries[i], &c->entries[i + 1],
            (c->count - i - 1) * sizeof(UCacheEntry));
    c->count--;
}

/* ------------------------------------------------------------ */

int utinydb_enable_query_cache(UTinyDB *db, int max_size)
{
    if (!db) return -1;
    utdb__lock(db);
    if (max_size < 1) {
        db->last_error = UTINYDB_ERR_INVALID;
        utdb__unlock(db);
        return -1;
    }
    UQueryCache *c = cache_of(db);
    if (!c) {
        c = (UQueryCache *)utdb__malloc(sizeof *c);
        memset(c, 0, sizeof *c);
        c->max_size = max_size;
        c->enabled = 1;
        db->query_cache = c;
    } else {
        c->enabled = 1;
        if (max_size != c->max_size) {
            c->max_size = max_size;
            while (c->count > (size_t)c->max_size)
                cache_drop_at(c, c->count - 1);
        }
    }
    utdb__unlock(db);
    return 0;
}

void utinydb_disable_query_cache(UTinyDB *db)
{
    UQueryCache *c = cache_of(db);
    if (c) c->enabled = 0;   /* entries + counters kept (python) */
}

void utinydb_clear_query_cache(UTinyDB *db)
{
    UQueryCache *c = cache_of(db);
    if (!c) return;
    for (size_t i = 0; i < c->count; i++) entry_clear(&c->entries[i]);
    c->count = 0;
}

long utinydb_query_cache_hits(const UTinyDB *db)
{
    UQueryCache *c = cache_of(db);
    return c ? c->hits : 0;
}

long utinydb_query_cache_misses(const UTinyDB *db)
{
    UQueryCache *c = cache_of(db);
    return c ? c->misses : 0;
}

long utinydb_query_cache_size(const UTinyDB *db)
{
    UQueryCache *c = cache_of(db);
    return c ? (long)c->count : 0;
}

int utinydb_query_cache_enabled(const UTinyDB *db)
{
    UQueryCache *c = cache_of(db);
    return (c && c->enabled) ? 1 : 0;
}

/* ------------------------------------------------------------ *
 * Internal: used by ucol_find / invalidation
 * ------------------------------------------------------------ */

void utdb__cache_free(UTinyDB *db)
{
    if (!db || !db->query_cache) return;
    UQueryCache *c = (UQueryCache *)db->query_cache;
    utinydb_clear_query_cache(db);
    utdb__free(c->entries);   /* the array itself, not just slots */
    utdb__free(c);
    db->query_cache = NULL;
}

void utdb__cache_invalidate(UTinyDB *db, const char *collection)
{
    UQueryCache *c = cache_of(db);
    if (!c || c->count == 0) return;
    if (collection == NULL) {
        utinydb_clear_query_cache(db);
        return;
    }
    size_t clen = strlen(collection);
    for (size_t i = 0; i < c->count;) {
        if (strncmp(c->entries[i].key, collection, clen) == 0 &&
            c->entries[i].key[clen] == '\x1f') {
            cache_drop_at(c, i);
        } else {
            i++;
        }
    }
}

/* Look up a cached result. On hit the entry is moved to the LRU
 * end and its borrowed refs are appended to `out` (a fresh UVec the
 * caller owns). Returns 1 on hit, 0 on miss. */
int utdb__cache_get(UTinyDB *db, const char *collection,
                    const UDoc *cond, UVec *out)
{
    UQueryCache *c = cache_of(db);
    if (!c || !c->enabled || !cond) return 0;
    char *key = make_key(collection, cond);
    if (!key) return 0;
    int found = -1;
    for (size_t i = 0; i < c->count; i++) {
        if (strcmp(c->entries[i].key, key) == 0) {
            found = (int)i;
            break;
        }
    }
    utdb__free(key);
    if (found < 0) {
        c->misses++;
        return 0;
    }
    /* move to LRU end */
    UCacheEntry e = c->entries[found];
    memmove(&c->entries[found], &c->entries[found + 1],
            (c->count - (size_t)found - 1) * sizeof(UCacheEntry));
    c->entries[c->count - 1] = e;
    c->hits++;
    for (size_t i = 0; i < e.n; i++)
        uvec_add(out, &e.refs[i]);
    return 1;
}

/* Store a result (borrowed refs). Evicts the oldest entry beyond
 * max_size. */
void utdb__cache_put(UTinyDB *db, const char *collection,
                     const UDoc *cond, UVec *refs)
{
    UQueryCache *c = cache_of(db);
    if (!c || !c->enabled || !cond) return;
    char *key = make_key(collection, cond);
    if (!key) return;

    /* replace existing key if present */
    for (size_t i = 0; i < c->count; i++) {
        if (strcmp(c->entries[i].key, key) == 0) {
            utdb__free(key);
            cache_drop_at(c, i);
            break;
        }
    }

    if (c->count == c->capacity) {
        size_t cap = c->capacity ? c->capacity * 2 : 8;
        UCacheEntry *grown = (UCacheEntry *)utdb__realloc(
            c->entries, cap * sizeof *grown);
        if (!grown) {
            utdb__free(key);
            return;
        }
        c->entries = grown;
        c->capacity = cap;
    }

    UCacheEntry *e = &c->entries[c->count];
    e->key = key;
    e->n = uvec_count(refs);
    e->refs = NULL;
    if (e->n > 0) {
        e->refs = (UDoc **)utdb__malloc(e->n * sizeof(UDoc *));
        if (!e->refs) {
            utdb__free(key);
            return;
        }
        for (size_t i = 0; i < e->n; i++)
            e->refs[i] = uvec_get_doc(refs, i);
    }
    c->count++;
    while (c->count > (size_t)c->max_size)
        cache_drop_at(c, 0);   /* oldest first (LRU) */
}
