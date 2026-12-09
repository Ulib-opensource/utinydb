/* Content codecs + pluggable storage + caching middleware (python
 * tests/test_storage_backends.py: TestCodecs, TestCachingMiddleware,
 * TestPluggableStorage::custom_backend). Cross-language format
 * parity verified against python gzip/hashlib fixtures. */
#include "utinydb.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CCHECK(cond)                                                  \
    do {                                                              \
        if (!(cond)) {                                                \
            utest_current_failed = 1;                                 \
            printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__,          \
                   #cond);                                            \
        }                                                             \
    } while (0)

static char *cc_read(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = (char *)malloc((size_t)n + 1);
    if (buf && fread(buf, 1, (size_t)n, f) != (size_t)n) {
        free(buf);
        buf = NULL;
    }
    fclose(f);
    if (buf) buf[n] = '\0';
    return buf;
}

static char *cc_strdup(const char *s)
{
    size_t n = strlen(s) + 1;
    char *d = (char *)malloc(n);
    if (d) memcpy(d, s, n);
    return d;
}

static void cc_remove(const char *path)
{
    remove(path);
    char lock[512];
    snprintf(lock, sizeof(lock), "%s.lock", path);
    remove(lock);
}

/* ---------- TestCodecs ---------- */

static void test_st_codec_compression_roundtrip(void)
{
    const char *path = "/tmp/utinydb_test_cc_gz.json";
    cc_remove(path);

    UTinyDBOptions o;
    utinydb_options_default(&o);
    o.codec = UTINYDB_CODEC_GZIP;
    UTinyDB *db = utinydb_open_full(path, &o);
    CCHECK(db != NULL);
    if (db) {
        UCollection *users = utinydb_collection(db, "users");
        UDoc *a = udoc_new();
        udoc_set_str(a, "name", "Alice");
        ucol_insert(users, a);
        udoc_free(a);
        utinydb_close(db);
    }
    char *raw = cc_read(path);
    CCHECK(raw != NULL);
    if (raw) {
        CCHECK(strncmp(raw, "UTDBZ1:", 7) == 0);
        free(raw);
    }
    /* reopen with the codec: decode + count */
    UTinyDB *db2 = utinydb_open_full(path, &o);
    CCHECK(db2 != NULL);
    if (db2) {
        CCHECK(ucol_count(utinydb_get_collection(db2, "users")) == 1);
        utinydb_close(db2);
    }
    cc_remove(path);
}

static void test_st_codec_compression_reads_plain(void)
{
    const char *path = "/tmp/utinydb_test_cc_plain.json";
    cc_remove(path);
    /* plain file written without any codec */
    UTinyDB *db = utinydb_open(path);
    CCHECK(db != NULL);
    if (db) {
        UCollection *users = utinydb_collection(db, "users");
        UDoc *a = udoc_new();
        udoc_set_str(a, "name", "Alice");
        ucol_insert(users, a);
        udoc_free(a);
        utinydb_close(db);
    }
    /* plain file loads even when a codec is configured */
    UTinyDBOptions o;
    utinydb_options_default(&o);
    o.codec = UTINYDB_CODEC_GZIP;
    UTinyDB *db2 = utinydb_open_full(path, &o);
    CCHECK(db2 != NULL);
    if (db2) {
        CCHECK(ucol_count(utinydb_get_collection(db2, "users")) == 1);
        utinydb_close(db2);
    }
    cc_remove(path);
}

static void test_st_codec_encryption_roundtrip(void)
{
    const char *path = "/tmp/utinydb_test_cc_enc.json";
    cc_remove(path);

    UTinyDBOptions o;
    utinydb_options_default(&o);
    o.codec = UTINYDB_CODEC_ENCRYPT;
    o.passphrase = "s3cret";
    UTinyDB *db = utinydb_open_full(path, &o);
    CCHECK(db != NULL);
    if (db) {
        UCollection *users = utinydb_collection(db, "users");
        UDoc *a = udoc_new();
        udoc_set_str(a, "name", "Alice");
        udoc_set_str(a, "ssn", "123-45-6789");
        ucol_insert(users, a);
        udoc_free(a);
        utinydb_close(db);
    }
    char *raw = cc_read(path);
    CCHECK(raw != NULL);
    if (raw) {
        CCHECK(strncmp(raw, "UTDBE1:", 7) == 0);
        CCHECK(strstr(raw, "123-45-6789") == NULL);   /* not plaintext */
        free(raw);
    }
    UTinyDB *db2 = utinydb_open_full(path, &o);
    CCHECK(db2 != NULL);
    if (db2) {
        UDoc *first = ucol_get(utinydb_get_collection(db2, "users"), 1);
        CCHECK(first != NULL);
        if (first) {
            const char *ssn = udoc_get_str(first, "ssn");
            CCHECK(ssn && strcmp(ssn, "123-45-6789") == 0);
        }
        utinydb_close(db2);
    }
    cc_remove(path);
}

static void test_st_codec_encryption_requires_passphrase(void)
{
    const char *path = "/tmp/utinydb_test_cc_nopass.json";
    cc_remove(path);

    UTinyDBOptions o;
    utinydb_options_default(&o);
    o.codec = UTINYDB_CODEC_ENCRYPT;
    o.passphrase = NULL;
    UTinyDB *db = utinydb_open_full(path, &o);
    CCHECK(db == NULL);   /* EncryptionMiddleware requires a passphrase */
    cc_remove(path);
}

static void test_st_codec_requires_file_storage(void)
{
    const char *path = "/tmp/utinydb_test_cc_st.json";
    cc_remove(path);
    UTinyDBStorage *file = utinydb_storage_file(path, 0);
    CCHECK(file != NULL);

    UTinyDBOptions o;
    utinydb_options_default(&o);
    o.codec = UTINYDB_CODEC_GZIP;
    UTinyDB *db = utinydb_open_storage(file, &o);
    CCHECK(db == NULL);   /* codecs are file-only */

    /* without the codec the same storage opens fine */
    utinydb_options_default(&o);
    db = utinydb_open_storage(file, &o);
    CCHECK(db != NULL);
    if (db) utinydb_close(db);
    utinydb_storage_free(file);
    cc_remove(path);
}

/* ---------- TestPluggableStorage::custom_backend ---------- */

typedef struct {
    char *payload;   /* last saved JSON text */
} dict_ctx;

static char *dict_load(void *ctx)
{
    dict_ctx *d = (dict_ctx *)ctx;
    return d->payload ? cc_strdup(d->payload) : NULL;
}

static int dict_save(void *ctx, const char *json)
{
    dict_ctx *d = (dict_ctx *)ctx;
    free(d->payload);
    d->payload = cc_strdup(json);
    return d->payload != NULL;
}

static void test_st_custom_backend(void)
{
    dict_ctx dc;
    dc.payload = NULL;
    UTinyDBStorage st;
    st.ctx = &dc;
    st.load = dict_load;
    st.save = dict_save;
    st.stamp = NULL;
    st.destroy = NULL;

    UTinyDBOptions o;
    utinydb_options_default(&o);
    UTinyDB *db = utinydb_open_storage(&st, &o);
    CCHECK(db != NULL);
    if (db) {
        UCollection *users = utinydb_collection(db, "users");
        UDoc *a = udoc_new();
        udoc_set_str(a, "name", "Alice");
        ucol_insert(users, a);
        udoc_free(a);
        utinydb_close(db);   /* flush through the backend */
    }
    CCHECK(dc.payload != NULL);
    if (dc.payload) {
        CCHECK(strstr(dc.payload, "\"users\"") != NULL);
        CCHECK(strstr(dc.payload, "\"_meta\"") != NULL);
        free(dc.payload);
    }
}

/* ---------- TestCachingMiddleware ---------- */

static void test_st_cache_write_through(void)
{
    const char *path = "/tmp/utinydb_test_cc_wt.json";
    cc_remove(path);

    UTinyDBStorage *file = utinydb_storage_file(path, 0);
    UTinyDBStorage *mw = utinydb_storage_caching(file);
    CCHECK(file && mw);

    UTinyDBOptions o;
    utinydb_options_default(&o);
    UTinyDB *db = utinydb_open_storage(mw, &o);
    CCHECK(db != NULL);
    if (db) {
        UCollection *users = utinydb_collection(db, "users");
        UDoc *a = udoc_new();
        udoc_set_str(a, "name", "Alice");
        ucol_insert(users, a);
        udoc_free(a);
        utinydb_close(db);   /* write-through */
    }
    /* second open with the same middleware: cache is warm */
    UTinyDB *db2 = utinydb_open_storage(mw, &o);
    CCHECK(db2 != NULL);
    if (db2) {
        CCHECK(ucol_count(utinydb_get_collection(db2, "users")) == 1);
        utinydb_close(db2);
    }
    utinydb_storage_free(mw);
    utinydb_storage_free(file);
    cc_remove(path);
}

static void test_st_cache_invalidate_reread(void)
{
    const char *path = "/tmp/utinydb_test_cc_inv.json";
    cc_remove(path);

    UTinyDBStorage *file = utinydb_storage_file(path, 0);
    UTinyDBStorage *mw = utinydb_storage_caching(file);
    CCHECK(file && mw);

    /* missing file -> empty (python load() == {}) */
    char *d = mw->load(mw->ctx);
    CCHECK(d == NULL);

    CCHECK(mw->save(mw->ctx,
        "{\"users\":[{\"_id\":1,\"name\":\"A\"}],\"_meta\":{\"version\":1}}")
        == 1);
    d = mw->load(mw->ctx);
    CCHECK(d != NULL && strstr(d, "\"A\"") != NULL);
    free(d);

    utinydb_storage_cache_invalidate(mw);

    /* external rewrite */
    FILE *f = fopen(path, "wb");
    CCHECK(f != NULL);
    if (f) {
        fputs("{\"users\":[{\"_id\":1,\"name\":\"B\"}],"
              "\"_meta\":{\"version\":1}}", f);
        fclose(f);
    }
    d = mw->load(mw->ctx);
    CCHECK(d != NULL && strstr(d, "\"B\"") != NULL);
    free(d);

    utinydb_storage_free(mw);
    utinydb_storage_free(file);
    cc_remove(path);
}

static void test_st_cache_unbound_raises(void)
{
    UTinyDBStorage *mw = utinydb_storage_caching(NULL);
    CCHECK(mw != NULL);
    if (mw) {
        /* unbound: load reports failure (python UTinyDBError) */
        char *d = mw->load(mw->ctx);
        CCHECK(d == NULL);
        CCHECK(mw->save(mw->ctx, "{}") == 0);
        utinydb_storage_free(mw);
    }
}
