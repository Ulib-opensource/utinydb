/*
 * utinydb_codec.cpp — content codecs (gzip compression, passphrase
 * encryption) — C++ port of c/src/utinydb_codec.c, same wire format:
 *   UTDBZ1: + base64(gzip(json))
 *   UTDBE1: + base64(nonce16 || sha256-keystream XOR)
 * zlib's stable ABI is declared here (zlib.h not installed in
 * minimal environments) and linked with extern "C".
 */
#include "utinydb.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

/* codec ids mirror enum class Codec { None=0, Gzip=1, Encrypt=2 } */
#define UTINYDB_CODEC_NONE    0
#define UTINYDB_CODEC_GZIP    1
#define UTINYDB_CODEC_ENCRYPT 2

/* ---------------- zlib ABI (stable since zlib 1.0) ---------------- */

extern "C" {

typedef void *(*z_alloc_fn)(void *opaque, unsigned int items,
                            unsigned int size);
typedef void (*z_free_fn)(void *opaque, void *address);

typedef struct z_stream_s {
    const unsigned char *next_in;
    unsigned int         avail_in;
    unsigned long        total_in;
    unsigned char       *next_out;
    unsigned int         avail_out;
    unsigned long        total_out;
    const char          *msg;
    struct internal_state *state;
    z_alloc_fn           zalloc;
    z_free_fn            zfree;
    void                *opaque;
    int                  data_type;
    unsigned long        adler;
    unsigned long        reserved;
} z_stream;

#define Z_OK             0
#define Z_STREAM_END     1
#define Z_DATA_ERROR    (-3)
#define Z_BUF_ERROR     (-5)
#define Z_NO_FLUSH       0
#define Z_FINISH         4
#define Z_DEFLATED       8
#define Z_DEFAULT_STRATEGY 0

int deflateInit2_(z_stream *strm, int level, int method,
                  int window_bits, int mem_level, int strategy,
                  const char *version, int stream_size);
int deflate(z_stream *strm, int flush);
int deflateEnd(z_stream *strm);
int inflateInit2_(z_stream *strm, int window_bits,
                  const char *version, int stream_size);
int inflate(z_stream *strm, int flush);
int inflateEnd(z_stream *strm);

}  /* extern "C" */

static int zs_init_deflate(z_stream *s, int level)
{
    return deflateInit2_(s, level, Z_DEFLATED, 15 + 16, 8,
                         Z_DEFAULT_STRATEGY, "1.2.13",
                         static_cast<int>(sizeof(z_stream)));
}
static int zs_init_inflate(z_stream *s)
{
    return inflateInit2_(s, 15 + 16, "1.2.13",
                         static_cast<int>(sizeof(z_stream)));
}

/* ---------------- base64 (RFC 4648, no newlines) ---------------- */

static const char b64tab[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static std::string b64_encode(const unsigned char *in, size_t len)
{
    std::string out;
    out.reserve(4 * ((len + 2) / 3));
    size_t i = 0;
    while (i + 2 < len) {
        unsigned v = (in[i] << 16) | (in[i + 1] << 8) | in[i + 2];
        out.push_back(b64tab[(v >> 18) & 63]);
        out.push_back(b64tab[(v >> 12) & 63]);
        out.push_back(b64tab[(v >> 6) & 63]);
        out.push_back(b64tab[v & 63]);
        i += 3;
    }
    if (i < len) {
        unsigned v = static_cast<unsigned>(in[i]) << 16;
        if (i + 1 < len) v |= static_cast<unsigned>(in[i + 1]) << 8;
        out.push_back(b64tab[(v >> 18) & 63]);
        out.push_back(b64tab[(v >> 12) & 63]);
        out.push_back((i + 1 < len) ? b64tab[(v >> 6) & 63] : '=');
        out.push_back('=');
    }
    return out;
}

static int b64_val(int c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

static bool b64_decode(const std::string &in, std::vector<unsigned char> &out)
{
    out.clear();
    unsigned acc = 0;
    int nbits = 0;
    for (size_t i = 0; i < in.size(); i++) {
        char c = in[i];
        if (c == '=' || c == '\n' || c == '\r') break;
        int v = b64_val(static_cast<unsigned char>(c));
        if (v < 0) return false;
        acc = (acc << 6) | static_cast<unsigned>(v);
        nbits += 6;
        if (nbits >= 8) {
            nbits -= 8;
            out.push_back(static_cast<unsigned char>((acc >> nbits) & 0xFF));
        }
    }
    return true;
}

/* ---------------- SHA-256 (FIPS 180-4) ---------------- */

static const uint32_t sha_k[64] = {
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,
    0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,
    0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,0xe49b69c1,0xefbe4786,
    0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
    0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,
    0x06ca6351,0x14292967,0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,
    0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,
    0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,
    0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,
    0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2
};

static uint32_t rotr32(uint32_t x, int n)
{
    return (x >> n) | (x << (32 - n));
}

static void sha256_compress(uint32_t h[8], const unsigned char block[64])
{
    uint32_t w[64];
    for (int i = 0; i < 16; i++)
        w[i] = (static_cast<uint32_t>(block[i * 4]) << 24)
             | (static_cast<uint32_t>(block[i * 4 + 1]) << 16)
             | (static_cast<uint32_t>(block[i * 4 + 2]) << 8)
             | static_cast<uint32_t>(block[i * 4 + 3]);
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18)
                    ^ (w[i - 15] >> 3);
        uint32_t s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19)
                    ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
    uint32_t e = h[4], f = h[5], g = h[6], hh = h[7];
    for (int i = 0; i < 64; i++) {
        uint32_t S1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t t1 = hh + S1 + ch + sha_k[i] + w[i];
        uint32_t S0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
        uint32_t mj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t t2 = S0 + mj;
        hh = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d;
    h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
}

static void sha256(const unsigned char *data, size_t len,
                   unsigned char out[32])
{
    uint32_t h[8] = {
        0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,
        0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19
    };
    uint64_t bits = static_cast<uint64_t>(len) * 8;
    size_t off = 0;
    while (len - off >= 64) {
        sha256_compress(h, data + off);
        off += 64;
    }
    unsigned char block[64];
    size_t rem = len - off;
    memset(block, 0, 64);
    if (rem) memcpy(block, data + off, rem);
    block[rem] = 0x80;
    if (rem >= 56) {
        sha256_compress(h, block);
        memset(block, 0, 64);
    }
    for (int i = 0; i < 8; i++)
        block[63 - i] = static_cast<unsigned char>(bits >> (8 * i));
    sha256_compress(h, block);
    for (int i = 0; i < 8; i++) {
        out[i * 4]     = static_cast<unsigned char>(h[i] >> 24);
        out[i * 4 + 1] = static_cast<unsigned char>(h[i] >> 16);
        out[i * 4 + 2] = static_cast<unsigned char>(h[i] >> 8);
        out[i * 4 + 3] = static_cast<unsigned char>(h[i]);
    }
}

/* ---------------- gzip (compresslevel 6, like python gzip) -------- */

static bool gzip_compress(const std::string &in, std::string &out)
{
    z_stream s;
    memset(&s, 0, sizeof(s));
    if (zs_init_deflate(&s, 6) != Z_OK) return false;
    std::vector<unsigned char> buf(in.size() + in.size() / 2 + 64);
    s.next_in = reinterpret_cast<const unsigned char *>(in.data());
    s.avail_in = static_cast<unsigned>(in.size());
    s.next_out = buf.data();
    s.avail_out = static_cast<unsigned>(buf.size());
    int rc = deflate(&s, Z_FINISH);
    if (rc != Z_STREAM_END) {
        size_t used = buf.size() - s.avail_out;
        buf.resize(buf.size() * 4);
        s.next_out = buf.data() + used;
        s.avail_out = static_cast<unsigned>(buf.size() - used);
        rc = deflate(&s, Z_FINISH);
        if (rc != Z_STREAM_END) {
            deflateEnd(&s);
            return false;
        }
    }
    out.assign(reinterpret_cast<char *>(buf.data()), buf.size() - s.avail_out);
    deflateEnd(&s);
    return true;
}

static bool gzip_decompress(const std::string &in, std::string &out)
{
    z_stream s;
    memset(&s, 0, sizeof(s));
    if (zs_init_inflate(&s) != Z_OK) return false;
    std::vector<unsigned char> buf(in.size() * 4 + 1024);
    s.next_in = reinterpret_cast<const unsigned char *>(in.data());
    s.avail_in = static_cast<unsigned>(in.size());
    s.next_out = buf.data();
    s.avail_out = static_cast<unsigned>(buf.size());
    for (;;) {
        unsigned long in_before = s.total_in;
        unsigned long out_before = s.total_out;
        int rc = inflate(&s, Z_NO_FLUSH);
        if (rc == Z_STREAM_END) break;
        if (rc != Z_OK && rc != Z_BUF_ERROR) {
            inflateEnd(&s);
            return false;
        }
        if (rc == Z_BUF_ERROR && s.total_in == in_before
            && s.total_out == out_before) {
            inflateEnd(&s);
            return false;   /* no progress: corrupt stream */
        }
        if (s.avail_out == 0) {
            size_t used = buf.size();
            buf.resize(buf.size() * 2);
            s.next_out = buf.data() + used;
            s.avail_out = static_cast<unsigned>(buf.size() - used);
        } else if (s.avail_in == 0) {
            inflateEnd(&s);
            return false;   /* truncated stream */
        }
    }
    out.assign(reinterpret_cast<char *>(buf.data()), s.total_out);
    inflateEnd(&s);
    return true;
}

/* ---------------- codec API ---------------- */

static const char *const Z_PREFIX = "UTDBZ1:";
static const char *const E_PREFIX = "UTDBE1:";

static bool read_nonce(unsigned char nonce[16])
{
    FILE *f = fopen("/dev/urandom", "rb");
    if (!f) return false;
    size_t n = fread(nonce, 1, 16, f);
    fclose(f);
    return n == 16;
}

static void keystream(const std::string &passphrase,
                      const unsigned char nonce[16], size_t len,
                      std::vector<unsigned char> &ks)
{
    ks.clear();
    ks.reserve(len + 32);
    unsigned char digest[32];
    uint64_t counter = 0;
    while (ks.size() < len) {
        std::string msg;
        msg.reserve(passphrase.size() + 24);
        msg.append(passphrase);
        msg.append(reinterpret_cast<const char *>(nonce), 16);
        for (int i = 0; i < 8; i++)
            msg.push_back(static_cast<char>(counter >> (56 - 8 * i)));
        sha256(reinterpret_cast<const unsigned char *>(msg.data()),
               msg.size(), digest);
        size_t n = len - ks.size();
        if (n > 32) n = 32;
        ks.insert(ks.end(), digest, digest + n);
        counter++;
    }
}

namespace utinydb {
namespace detail {

std::optional<std::string> codecEncode(const std::string &content,
                                       Codec codec,
                                       const std::string &passphrase)
{
    if (codec == Codec::Gzip) {
        std::string gz;
        if (!gzip_compress(content, gz)) return std::nullopt;
        std::string b64 = b64_encode(
            reinterpret_cast<const unsigned char *>(gz.data()), gz.size());
        return std::string(Z_PREFIX) + b64;
    }
    if (codec == Codec::Encrypt) {
        if (passphrase.empty()) return std::nullopt;
        unsigned char nonce[16];
        if (!read_nonce(nonce)) return std::nullopt;
        std::vector<unsigned char> ks;
        keystream(passphrase, nonce, content.size(), ks);
        std::string cipher;
        cipher.resize(content.size());
        for (size_t i = 0; i < content.size(); i++)
            cipher[i] = static_cast<char>(
                static_cast<unsigned char>(content[i]) ^ ks[i]);
        std::string blob;
        blob.reserve(16 + cipher.size());
        blob.append(reinterpret_cast<const char *>(nonce), 16);
        blob.append(cipher);
        std::string b64 = b64_encode(
            reinterpret_cast<const unsigned char *>(blob.data()), blob.size());
        return std::string(E_PREFIX) + b64;
    }
    return std::nullopt;   /* Codec::None: caller keeps raw content */
}

std::optional<std::string> codecDecode(const std::string &content,
                                       Codec codec,
                                       const std::string &passphrase)
{
    if (codec == Codec::Gzip) {
        size_t plen = strlen(Z_PREFIX);
        if (content.compare(0, plen, Z_PREFIX) != 0)
            return content;   /* plain file loads anyway */
        std::vector<unsigned char> blob;
        if (!b64_decode(content.substr(plen), blob)) return std::nullopt;
        std::string out;
        if (!gzip_decompress(std::string(reinterpret_cast<char *>(blob.data()),
                                         blob.size()), out))
            return std::nullopt;
        return out;
    }
    if (codec == Codec::Encrypt) {
        size_t plen = strlen(E_PREFIX);
        if (content.compare(0, plen, E_PREFIX) != 0)
            return content;   /* plain file loads anyway */
        if (passphrase.empty()) return std::nullopt;
        std::vector<unsigned char> blob;
        if (!b64_decode(content.substr(plen), blob)) return std::nullopt;
        if (blob.size() < 16) return std::nullopt;
        const unsigned char *nonce = blob.data();
        const unsigned char *cipher = blob.data() + 16;
        size_t raw_len = blob.size() - 16;
        std::vector<unsigned char> ks;
        keystream(passphrase, nonce, raw_len, ks);
        std::string out;
        out.resize(raw_len);
        for (size_t i = 0; i < raw_len; i++)
            out[i] = static_cast<char>(cipher[i] ^ ks[i]);
        return out;
    }
    return std::nullopt;
}

}  /* namespace detail */
}  /* namespace utinydb */
