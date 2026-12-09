// Content codecs + pluggable storage + caching middleware (python
// tests/test_storage_backends.py: TestCodecs, TestCachingMiddleware,
// TestPluggableStorage::custom_backend). Format parity with python
// verified via the shared UTDBZ1:/UTDBE1: wire format.
#include "utinydb.hpp"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>

#define CCHECK(cond) ASSERT((cond), #cond)

static std::string cc_read(const std::string &p)
{
    std::ifstream f(p);
    return std::string((std::istreambuf_iterator<char>(f)),
                       std::istreambuf_iterator<char>());
}

static void cc_remove(const std::string &p)
{
    std::remove(p.c_str());
    std::remove((p + ".lock").c_str());
}

/* ---------- TestCodecs ---------- */

static void test_st_codec_compression_roundtrip()
{
    const char *path = "/tmp/utinydb_test_cc_gz.json";
    cc_remove(path);

    utinydb::OpenOptions o;
    o.codec = utinydb::Codec::Gzip;
    auto db = utinydb::Database::open(path, o);
    CCHECK(db != nullptr);
    if (db) {
        utinydb::Doc a;
        a.set_str("name", "Alice");
        db->collection("users").insert(a);
        db.reset();
    }
    std::string raw = cc_read(path);
    CCHECK(!raw.empty());
    CCHECK(raw.compare(0, 7, "UTDBZ1:") == 0);

    auto db2 = utinydb::Database::open(path, o);
    CCHECK(db2 != nullptr);
    if (db2) {
        CCHECK(db2->collection("users").count() == 1);
        db2.reset();
    }
    cc_remove(path);
}

static void test_st_codec_compression_reads_plain()
{
    const char *path = "/tmp/utinydb_test_cc_plain.json";
    cc_remove(path);
    {
        auto db = utinydb::Database::open(path);
        CCHECK(db != nullptr);
        if (db) {
            utinydb::Doc a;
            a.set_str("name", "Alice");
            db->collection("users").insert(a);
        }
    }
    /* plain file loads even when a codec is configured */
    utinydb::OpenOptions o;
    o.codec = utinydb::Codec::Gzip;
    auto db2 = utinydb::Database::open(path, o);
    CCHECK(db2 != nullptr);
    if (db2) {
        CCHECK(db2->collection("users").count() == 1);
        db2.reset();
    }
    cc_remove(path);
}

static void test_st_codec_encryption_roundtrip()
{
    const char *path = "/tmp/utinydb_test_cc_enc.json";
    cc_remove(path);

    utinydb::OpenOptions o;
    o.codec = utinydb::Codec::Encrypt;
    o.passphrase = "s3cret";
    auto db = utinydb::Database::open(path, o);
    CCHECK(db != nullptr);
    if (db) {
        utinydb::Doc a;
        a.set_str("name", "Alice");
        a.set_str("ssn", "123-45-6789");
        db->collection("users").insert(a);
        db.reset();
    }
    std::string raw = cc_read(path);
    CCHECK(!raw.empty());
    CCHECK(raw.compare(0, 7, "UTDBE1:") == 0);
    CCHECK(raw.find("123-45-6789") == std::string::npos);   /* not plain */

    auto db2 = utinydb::Database::open(path, o);
    CCHECK(db2 != nullptr);
    if (db2) {
        CCHECK(db2->collection("users").count() == 1);
        /* verify the value round-trips through a query */
        utinydb::Doc q;
        q.set_str("ssn", "123-45-6789");
        CCHECK(db2->collection("users").find(q).size() == 1);
        db2.reset();
    }
    cc_remove(path);
}

static void test_st_codec_encryption_requires_passphrase()
{
    const char *path = "/tmp/utinydb_test_cc_nopass.json";
    cc_remove(path);

    utinydb::OpenOptions o;
    o.codec = utinydb::Codec::Encrypt;   /* passphrase empty */
    auto db = utinydb::Database::open(path, o);
    CCHECK(db == nullptr);   /* EncryptionMiddleware requires a passphrase */
    cc_remove(path);
}

static void test_st_codec_requires_file_storage()
{
    const char *path = "/tmp/utinydb_test_cc_st.json";
    cc_remove(path);
    auto file = std::make_shared<utinydb::FileStorage>(path);
    CCHECK(file != nullptr);

    utinydb::OpenOptions o;
    o.codec = utinydb::Codec::Gzip;
    auto db = utinydb::Database::open(file, o);
    CCHECK(db == nullptr);   /* codecs are file-only */

    utinydb::OpenOptions plain;
    db = utinydb::Database::open(file, plain);
    CCHECK(db != nullptr);
    db.reset();
    cc_remove(path);
}

/* ---------- TestPluggableStorage::custom_backend ---------- */

namespace {

class DictBackend : public utinydb::Storage {
public:
    std::optional<std::string> load() override
    {
        if (payload.empty()) return std::nullopt;
        return payload;
    }
    bool save(const std::string &json) override
    {
        payload = json;
        return true;
    }
    std::string payload;
};

}  // namespace

static void test_st_custom_backend()
{
    auto backend = std::make_shared<DictBackend>();
    utinydb::OpenOptions o;
    auto db = utinydb::Database::open(backend, o);
    CCHECK(db != nullptr);
    if (db) {
        utinydb::Doc a;
        a.set_str("name", "Alice");
        db->collection("users").insert(a);
        db.reset();   /* flush through the backend */
    }
    CCHECK(backend->payload.find("\"users\"") != std::string::npos);
    CCHECK(backend->payload.find("\"_meta\"") != std::string::npos);
}

/* ---------- TestCachingMiddleware ---------- */

static void test_st_cache_write_through()
{
    const char *path = "/tmp/utinydb_test_cc_wt.json";
    cc_remove(path);

    auto file = std::make_shared<utinydb::FileStorage>(path);
    auto mw = std::make_shared<utinydb::CachingStorage>(file);

    utinydb::OpenOptions o;
    auto db = utinydb::Database::open(mw, o);
    CCHECK(db != nullptr);
    if (db) {
        utinydb::Doc a;
        a.set_str("name", "Alice");
        db->collection("users").insert(a);
        db.reset();   /* write-through */
    }
    /* second open with the same middleware: cache is warm */
    auto db2 = utinydb::Database::open(mw, o);
    CCHECK(db2 != nullptr);
    if (db2) {
        CCHECK(db2->collection("users").count() == 1);
        db2.reset();
    }
    cc_remove(path);
}

static void test_st_cache_invalidate_reread()
{
    const char *path = "/tmp/utinydb_test_cc_inv.json";
    cc_remove(path);

    auto file = std::make_shared<utinydb::FileStorage>(path);
    auto mw = std::make_shared<utinydb::CachingStorage>(file);

    /* missing file -> empty (python load() == {}) */
    CCHECK(!mw->load().has_value());

    CCHECK(mw->save(
        "{\"users\":[{\"_id\":1,\"name\":\"A\"}],\"_meta\":{\"version\":1}}"));
    auto d = mw->load();
    CCHECK(d.has_value() && d->find("\"A\"") != std::string::npos);

    mw->invalidate();

    /* external rewrite */
    {
        std::ofstream f(path);
        f << "{\"users\":[{\"_id\":1,\"name\":\"B\"}],"
             "\"_meta\":{\"version\":1}}";
    }
    d = mw->load();
    CCHECK(d.has_value() && d->find("\"B\"") != std::string::npos);

    cc_remove(path);
}

static void test_st_cache_unbound_raises()
{
    auto mw = std::make_shared<utinydb::CachingStorage>(nullptr);
    /* unbound: load reports failure (python UTinyDBError) */
    CCHECK(!mw->load().has_value());
    CCHECK(!mw->save("{}"));
}
