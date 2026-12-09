/*
 * utinydb_jsonl.c — JSON Lines import/export + Database.import_from.
 *
 * Feature parity with the Python reference (Collection.to_jsonl /
 * from_jsonl / _import_rows, Database.import_from).
 */

#include "utinydb.h"
#include "utinydb_internal.h"

#include <stdio.h>
#include <string.h>

/* ------------------------------------------------------------ *
 * Helpers
 * ------------------------------------------------------------ */

static int mode_valid(UtImportMode mode)
{
    return mode == UTINYDB_IMPORT_MERGE ||
           mode == UTINYDB_IMPORT_UPSERT ||
           mode == UTINYDB_IMPORT_REPLACE;
}

/* Read a whole file into a malloc'd buffer (NULL on I/O error). */
static char *read_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return NULL;
    }
    long sz = ftell(f);
    if (sz < 0) {
        fclose(f);
        return NULL;
    }
    rewind(f);
    char *buf = utdb__malloc((size_t)sz + 1);
    size_t n = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    buf[n] = '\0';
    return buf;
}

static int id_taken(const UCollection *col, int id)
{
    for (size_t i = 0; i < col->count; i++)
        if (col->docs[i]->_id == id) return 1;
    return 0;
}

/* Take ownership of `rows`: each entry is either freed or stored in
 * the collection. Returns the number of rows processed. */
static int import_rows(UCollection *col, UDoc **rows, size_t n,
                       UtImportMode mode, int preserve_id)
{
    int processed = 0;
    int failed = 0;
    UCOL_LOCK(col);
    if (mode == UTINYDB_IMPORT_REPLACE) ucol_clear(col);
    for (size_t i = 0; i < n; i++) {
        UDoc *row = rows[i];
        if (!row) continue;

        long long given = 0;
        int has_id = udoc_try_get_int(row, "_id", &given) &&
                     given >= 1 && given <= 2147483647LL;
        int exists = has_id && ucol_get(col, (int)given) != NULL;

        if (mode == UTINYDB_IMPORT_UPSERT && exists) {
            ucol_update_by_id(col, (int)given, row);
            udoc_free(row);
            rows[i] = NULL;
            processed++;
            continue;
        }
        if (mode == UTINYDB_IMPORT_MERGE && exists) {
            udoc_free(row);         /* keep existing document */
            rows[i] = NULL;
            processed++;
            continue;
        }

        /* insert — keep a valid given _id when asked (python
         * insert(preserve_id=...)), else auto-increment */
        if (preserve_id && has_id && !id_taken(col, (int)given)) {
            row->_id = (int)given;
            udoc_set_int(row, "_id", given);
            if (row->_id >= col->next_id) col->next_id = row->_id + 1;
        } else {
            udoc_remove_field(row, "_id");
            row->_id = col->next_id++;
            udoc_set_int(row, "_id", (long long)row->_id);
        }
        /* unique indexes first — python insert raises BEFORE storing */
        if (utdb__indexes_before_insert(col, row) != 0) {
            udoc_free(row);
            rows[i] = NULL;
            for (size_t j = i + 1; j < n; j++) {
                if (rows[j]) udoc_free(rows[j]);
                rows[j] = NULL;
            }
            failed = 1;             /* ERR_CONSTRAINT, partial rows stay */
            break;
        }
        if (col->count == col->capacity) {
            size_t cap = col->capacity ? col->capacity * 2 : 8;
            col->docs = utdb__realloc(col->docs,
                                      cap * sizeof *col->docs);
            col->capacity = cap;
        }
        col->docs[col->count++] = row;
        utdb__indexes_after_insert(col, row);
        rows[i] = NULL;             /* ownership moved */
        processed++;
    }
    if (processed > 0) {
        utdb__cache_invalidate((UTinyDB *)col->db, col->name);
        utdb__auto_save((UTinyDB *)col->db);
    }
    UCOL_UNLOCK(col);
    return failed ? -1 : processed;
}

/* ------------------------------------------------------------ *
 * to_jsonl / from_jsonl
 * ------------------------------------------------------------ */

int ucol_to_jsonl(UCollection *col, const char *path)
{
    if (!col || !path) {
        if (col && col->db)
            ((UTinyDB *)col->db)->last_error = UTINYDB_ERR_NULL;
        return -1;
    }
    FILE *f = fopen(path, "wb");
    if (!f) {
        if (col->db) ((UTinyDB *)col->db)->last_error = UTINYDB_ERR_IO;
        return -1;
    }
    int io_err = 0;
    UCOL_LOCK(col);
    for (size_t i = 0; i < col->count; i++) {
        char *line = utinydb__json_write_doc(col->docs[i]);
        if (!line || fputs(line, f) == EOF || fputc('\n', f) == EOF)
            io_err = 1;
        utdb__free(line);
        if (io_err) break;
    }
    UCOL_UNLOCK(col);
    if (fclose(f) != 0) io_err = 1;
    if (io_err) {
        if (col->db) ((UTinyDB *)col->db)->last_error = UTINYDB_ERR_IO;
        return -1;
    }
    return 0;
}

int ucol_from_jsonl(UCollection *col, const char *path,
                    UtImportMode mode, int preserve_id)
{
    if (!col || !path) {
        if (col && col->db)
            ((UTinyDB *)col->db)->last_error = UTINYDB_ERR_NULL;
        return -1;
    }
    if (!mode_valid(mode)) {
        if (col->db) ((UTinyDB *)col->db)->last_error = UTINYDB_ERR_INVALID;
        return -1;
    }
    char *buf = read_file(path);
    if (!buf) {
        if (col->db) ((UTinyDB *)col->db)->last_error = UTINYDB_ERR_IO;
        return -1;
    }

    /* split into non-blank trimmed lines, parse each into a UDoc */
    size_t cap = 16, n = 0;
    UDoc **rows = utdb__malloc(cap * sizeof *rows);
    int json_err = 0;
    char *cursor = buf;
    while (*cursor && !json_err) {
        char *nl = strchr(cursor, '\n');
        char *end = nl ? nl : cursor + strlen(cursor);
        /* trim whitespace (python line.strip()) */
        while (cursor < end &&
               (*cursor == ' ' || *cursor == '\t' ||
                *cursor == '\r' || *cursor == '\n'))
            cursor++;
        while (end > cursor &&
               (end[-1] == ' ' || end[-1] == '\t' ||
                end[-1] == '\r' || end[-1] == '\n'))
            end--;
        if (end > cursor) {
            size_t len = (size_t)(end - cursor);
            char *line = utdb__malloc(len + 1);
            memcpy(line, cursor, len);
            line[len] = '\0';
            UDoc *doc = utinydb__json_parse_doc(line);
            utdb__free(line);
            if (!doc) {
                json_err = 1;       /* python: QueryError w/ line no */
                break;
            }
            if (n == cap) {
                cap *= 2;
                rows = utdb__realloc(rows, cap * sizeof *rows);
            }
            rows[n++] = doc;
        }
        if (!nl) break;
        cursor = nl + 1;
    }
    utdb__free(buf);

    if (json_err) {
        for (size_t i = 0; i < n; i++) udoc_free(rows[i]);
        utdb__free(rows);
        if (col->db) ((UTinyDB *)col->db)->last_error = UTINYDB_ERR_JSON;
        return -1;
    }

    int processed = import_rows(col, rows, n, mode, preserve_id);
    utdb__free(rows);
    return processed;
}

/* ------------------------------------------------------------ *
 * Database.import_from
 * ------------------------------------------------------------ */

int utinydb_import_from(UTinyDB *db, const char *path,
                        UtImportMode mode)
{
    if (!db || !path) {
        if (db) db->last_error = UTINYDB_ERR_NULL;
        return -1;
    }
    if (!mode_valid(mode)) {
        db->last_error = UTINYDB_ERR_INVALID;
        return -1;
    }
    char *buf = read_file(path);
    if (!buf) {
        db->last_error = UTINYDB_ERR_IO;
        return -1;
    }

    /* parse the incoming file into a temporary in-memory database
     * (the parser enforces the _id policy; _meta stays local) */
    UTinyDB *tmp = utinydb_memory();
    int ok = utinydb__json_parse(tmp, buf);
    utdb__free(buf);
    if (!ok) {
        db->last_error = UTINYDB_ERR_JSON;
        utinydb_close(tmp);
        return -1;
    }

    utdb__lock(db);
    if (mode == UTINYDB_IMPORT_REPLACE) {
        while (db->col_count > 0)
            utinydb_drop(db, db->collections[0]->name);
    }
    UtImportMode row_mode = (mode == UTINYDB_IMPORT_UPSERT)
                                ? UTINYDB_IMPORT_UPSERT
                                : UTINYDB_IMPORT_MERGE;
    for (size_t i = 0; i < tmp->col_count; i++) {
        const UCollection *src = tmp->collections[i];
        if (strcmp(src->name, "_meta") == 0) continue;
        UCollection *dst = utinydb_collection(db, src->name);
        if (!dst) continue;
        size_t n = src->count;
        if (n == 0) continue;
        UDoc **rows = utdb__malloc(n * sizeof *rows);
        for (size_t k = 0; k < n; k++)
            rows[k] = udoc_clone(src->docs[k]);
        if (import_rows(dst, rows, n, row_mode, 1) < 0) {
            utdb__free(rows);
            utdb__unlock(db);
            utdb__auto_save(db);    /* partial rows stay (python) */
            utinydb_close(tmp);
            return -1;              /* last_error = ERR_CONSTRAINT */
        }
        utdb__free(rows);
    }
    utdb__unlock(db);
    utdb__auto_save(db);
    utinydb_close(tmp);
    return 0;
}
