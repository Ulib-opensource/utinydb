/*
 * utinydb_codec.c — content codecs (gzip compression, passphrase
 * encryption) and base64 / SHA-256 primitives.
 *
 * Format parity with python/utinydb/middleware.py:
 *   UTDBZ1: + base64(gzip(json))          (CompressionMiddleware)
 *   UTDBE1: + base64(nonce16 || xor)      (EncryptionMiddleware)
 * where the XOR keystream is sha256(passphrase || nonce || counter_be64)
 * blocks.  decode() passes non-prefixed content through unchanged, so
 * plain files load even when a codec is configured (python behaviour).
 *
 * zlib is linked at build time; its stable public ABI is declared here
 * because zlib.h is not installed in minimal environments.
 */
#include "utinydb_internal.h"

#include <stdint.h>
#include <string.h>

/* ---------------- zlib ABI (stable since zlib 1.0) ---------------- */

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

extern int deflateInit2_(z_stream *strm, int level, int method,
                         int window_bits, int mem_level, int strategy,
                         const char *version, int stream_size);
extern int deflate(z_stream *strm, int flush);
extern int deflateEnd(z_stream *strm);
extern int inflateInit2_(z_stream *strm, int window_bits,
                         const char *version, int stream_size);
extern int inflate(z_stream *strm, int flush);
extern int inflateEnd(z_stream *strm);

static int zs_init_deflate(z_stream *s, int level)
{
    return deflateInit2_(s, level, Z_DEFLATED, 15 + 16, 8,
                         Z_DEFAULT_STRATEGY, "1.2.13",
                         (int)sizeof(z_stream));
}
static int zs_init_inflate(z_stream *s)
{
    return inflateInit2_(s, 15 + 16, "1.2.13", (int)sizeof(z_stream));
}

/* ---------------- base64 (RFC 4648, no newlines) ---------------- */

static const char b64tab[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static char *b64_encode(const unsigned char *in, size_t len)
{
    size_t out_len = 4 * ((len + 2) / 3);
    char *out = (char *)malloc(out_len + 1);
    if (!out) return NULL;
    size_t i = 0, j = 0;
    while (i + 2 < len) {
        unsigned v = (in[i] << 16) | (in[i + 1] << 8) | in[i + 2];
        out[j++] = b64tab[(v >> 18) & 63];
        out[j++] = b64tab[(v >> 12) & 63];
        out[j++] = b64tab[(v >> 6) & 63];
        out[j++] = b64tab[v & 63];
        i += 3;
    }
    if (i < len) {
        unsigned v = in[i] << 16;
        if (i + 1 < len) v |= in[i + 1] << 8;
        out[j++] = b64tab[(v >> 18) & 63];
        out[j++] = b64tab[(v >> 12) & 63];
        out[j++] = (i + 1 < len) ? b64tab[(v >> 6) & 63] : '=';
        out[j++] = '=';
    }
    out[j] = '\0';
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

/* returns malloc'd bytes; *out_len set; NULL on malformed input */
static unsigned char *b64_decode(const char *in, size_t *out_len)
{
    size_t len = strlen(in);
    size_t cap = len / 4 * 3 + 3;
    unsigned char *out = (unsigned char *)malloc(cap + 1);
    if (!out) return NULL;
    size_t j = 0;
    unsigned acc = 0;
    int nbits = 0;
    for (size_t i = 0; i < len; i++) {
        if (in[i] == '=' || in[i] == '\n' || in[i] == '\r') break;
        int v = b64_val((unsigned char)in[i]);
        if (v < 0) { free(out); return NULL; }
        acc = (acc << 6) | (unsigned)v;
        nbits += 6;
        if (nbits >= 8) {
            nbits -= 8;
            out[j++] = (unsigned char)((acc >> nbits) & 0xFF);
        }
    }
    out[j] = '\0';
    *out_len = j;
    return out;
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

static uint32_t rotr32(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

static void sha256_compress(uint32_t h[8], const unsigned char block[64])
{
    uint32_t w[64];
    for (int i = 0; i < 16; i++)
        w[i] = ((uint32_t)block[i * 4] << 24)
             | ((uint32_t)block[i * 4 + 1] << 16)
             | ((uint32_t)block[i * 4 + 2] << 8)
             | (uint32_t)block[i * 4 + 3];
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
    uint64_t bits = (uint64_t)len * 8;
    size_t off = 0;
    /* full blocks */
    while (len - off >= 64) {
        sha256_compress(h, data + off);
        off += 64;
    }
    /* final 1-2 padded blocks */
    unsigned char block[64];
    size_t rem = len - off;
    memset(block, 0, 64);
    if (rem) memcpy(block, data + off, rem);
    block[rem] = 0x80;
    if (rem >= 56) {
        sha256_compress(h, block);       /* 0x80 + zero pad only */
        memset(block, 0, 64);            /* final block: length only */
    }
    for (int i = 0; i < 8; i++)
        block[63 - i] = (unsigned char)(bits >> (8 * i));
    sha256_compress(h, block);
    for (int i = 0; i < 8; i++) {
        out[i * 4]     = (unsigned char)(h[i] >> 24);
        out[i * 4 + 1] = (unsigned char)(h[i] >> 16);
        out[i * 4 + 2] = (unsigned char)(h[i] >> 8);
        out[i * 4 + 3] = (unsigned char)(h[i]);
    }
}

/* ---------------- gzip (compresslevel 6, like python gzip) -------- */

static char *gzip_compress(const unsigned char *in, size_t len,
                           size_t *out_len)
{
    z_stream s;
    memset(&s, 0, sizeof(s));
    if (zs_init_deflate(&s, 6) != Z_OK) return NULL;
    size_t cap = len + len / 2 + 64;
    char *out = (char *)malloc(cap);
    if (!out) { deflateEnd(&s); return NULL; }
    s.next_in = in;
    s.avail_in = (unsigned)len;
    s.next_out = (unsigned char *)out;
    s.avail_out = (unsigned)cap;
    int rc = deflate(&s, Z_FINISH);
    if (rc != Z_STREAM_END) {
        /* grow once (inputs here are small JSON docs) */
        size_t used = cap - s.avail_out;
        cap *= 4;
        char *bigger = (char *)realloc(out, cap);
        if (!bigger) { deflateEnd(&s); free(out); return NULL; }
        out = bigger;
        s.next_out = (unsigned char *)out + used;
        s.avail_out = (unsigned)(cap - used);
        rc = deflate(&s, Z_FINISH);
        if (rc != Z_STREAM_END) {
            deflateEnd(&s);
            free(out);
            return NULL;
        }
    }
    *out_len = cap - s.avail_out;
    deflateEnd(&s);
    out[*out_len] = '\0';
    return out;
}

static unsigned char *gzip_decompress(const unsigned char *in, size_t len,
                                      size_t *out_len)
{
    z_stream s;
    memset(&s, 0, sizeof(s));
    if (zs_init_inflate(&s) != Z_OK) return NULL;
    size_t cap = len * 4 + 1024;
    unsigned char *out = (unsigned char *)malloc(cap);
    if (!out) { inflateEnd(&s); return NULL; }
    s.next_in = in;
    s.avail_in = (unsigned)len;
    s.next_out = out;
    s.avail_out = (unsigned)cap;
    for (;;) {
        unsigned long in_before = s.total_in;
        unsigned long out_before = s.total_out;
        int rc = inflate(&s, Z_NO_FLUSH);
        if (rc == Z_STREAM_END) break;
        if (rc != Z_OK && rc != Z_BUF_ERROR) {
            inflateEnd(&s);
            free(out);
            return NULL;
        }
        if (rc == Z_BUF_ERROR && s.total_in == in_before
            && s.total_out == out_before) {
            inflateEnd(&s);
            free(out);
            return NULL;   /* no progress: corrupt stream */
        }
        if (s.avail_out == 0) {
            size_t used = cap;
            cap *= 2;
            unsigned char *bigger = (unsigned char *)realloc(out, cap);
            if (!bigger) { inflateEnd(&s); free(out); return NULL; }
            out = bigger;
            s.next_out = out + used;
            s.avail_out = (unsigned)(cap - used);
        } else if (s.avail_in == 0) {
            inflateEnd(&s);
            free(out);
            return NULL;   /* truncated stream */
        }
    }
    *out_len = s.total_out;
    inflateEnd(&s);
    out[*out_len] = '\0';
    return out;
}

/* ---------------- codec API ---------------- */

#define UTDB_Z_PREFIX "UTDBZ1:"
#define UTDB_E_PREFIX "UTDBE1:"

char *utdb__codec_encode(const char *content, int codec,
                         const char *passphrase)
{
    if (codec == UTINYDB_CODEC_GZIP) {
        size_t gz_len = 0;
        char *gz = gzip_compress((const unsigned char *)content,
                                 strlen(content), &gz_len);
        if (!gz) return NULL;
        char *b64 = b64_encode((const unsigned char *)gz, gz_len);
        free(gz);
        if (!b64) return NULL;
        size_t plen = strlen(UTDB_Z_PREFIX);
        char *out = (char *)malloc(plen + strlen(b64) + 1);
        if (out) {
            memcpy(out, UTDB_Z_PREFIX, plen);
            strcpy(out + plen, b64);
        }
        free(b64);
        return out;
    }
    if (codec == UTINYDB_CODEC_ENCRYPT) {
        if (!passphrase || !passphrase[0]) return NULL;
        size_t raw_len = strlen(content);
        unsigned char nonce[16];
        FILE *f = fopen("/dev/urandom", "rb");
        if (!f || fread(nonce, 1, 16, f) != 16) {
            if (f) fclose(f);
            return NULL;
        }
        fclose(f);
        /* keystream: sha256(pass || nonce || counter_be64) blocks */
        size_t pass_len = strlen(passphrase);
        unsigned char *ks = (unsigned char *)malloc(raw_len + 32);
        if (!ks) return NULL;
        size_t ks_len = 0;
        unsigned char digest[32];
        uint64_t counter = 0;
        while (ks_len < raw_len) {
            /* build pass || nonce || counter */
            size_t mlen = pass_len + 16 + 8;
            unsigned char *msg = (unsigned char *)malloc(mlen);
            if (!msg) { free(ks); return NULL; }
            memcpy(msg, passphrase, pass_len);
            memcpy(msg + pass_len, nonce, 16);
            for (size_t i = 0; i < 8; i++)
                msg[pass_len + 16 + i] =
                    (unsigned char)(counter >> (uint64_t)(56 - 8 * i));
            sha256(msg, mlen, digest);
            free(msg);
            size_t n = raw_len - ks_len;
            if (n > 32) n = 32;
            memcpy(ks + ks_len, digest, n);
            ks_len += n;
            counter++;
        }
        unsigned char *cipher = (unsigned char *)malloc(raw_len);
        if (!cipher) { free(ks); return NULL; }
        for (size_t i = 0; i < raw_len; i++)
            cipher[i] = (unsigned char)((unsigned char)content[i] ^ ks[i]);
        free(ks);
        unsigned char *blob = (unsigned char *)malloc(16 + raw_len);
        if (!blob) { free(cipher); return NULL; }
        memcpy(blob, nonce, 16);
        memcpy(blob + 16, cipher, raw_len);
        free(cipher);
        char *b64 = b64_encode(blob, 16 + raw_len);
        free(blob);
        if (!b64) return NULL;
        size_t plen = strlen(UTDB_E_PREFIX);
        char *out = (char *)malloc(plen + strlen(b64) + 1);
        if (out) {
            memcpy(out, UTDB_E_PREFIX, plen);
            strcpy(out + plen, b64);
        }
        free(b64);
        return out;
    }
    return NULL;   /* codec none: caller keeps the raw content */
}

char *utdb__codec_decode(const char *content, int codec,
                         const char *passphrase)
{
    if (codec == UTINYDB_CODEC_GZIP) {
        size_t plen = strlen(UTDB_Z_PREFIX);
        if (strncmp(content, UTDB_Z_PREFIX, plen) != 0)
            return strdup(content);   /* plain file loads anyway */
        size_t b64_len = 0;
        unsigned char *blob = b64_decode(content + plen, &b64_len);
        if (!blob) return NULL;
        size_t gz_len = 0;
        unsigned char *gz = gzip_decompress(blob, b64_len, &gz_len);
        free(blob);
        if (!gz) return NULL;
        return (char *)gz;
    }
    if (codec == UTINYDB_CODEC_ENCRYPT) {
        size_t plen = strlen(UTDB_E_PREFIX);
        if (strncmp(content, UTDB_E_PREFIX, plen) != 0)
            return strdup(content);   /* plain file loads anyway */
        if (!passphrase || !passphrase[0]) return NULL;
        size_t b64_len = 0;
        unsigned char *blob = b64_decode(content + plen, &b64_len);
        if (!blob) return NULL;
        if (b64_len < 16) { free(blob); return NULL; }
        unsigned char *nonce = blob;
        unsigned char *cipher = blob + 16;
        size_t raw_len = b64_len - 16;
        size_t pass_len = strlen(passphrase);
        unsigned char *ks = (unsigned char *)malloc(raw_len + 32);
        if (!ks) { free(blob); return NULL; }
        size_t ks_len = 0;
        unsigned char digest[32];
        uint64_t counter = 0;
        while (ks_len < raw_len) {
            size_t mlen = pass_len + 16 + 8;
            unsigned char *msg = (unsigned char *)malloc(mlen);
            if (!msg) { free(ks); free(blob); return NULL; }
            memcpy(msg, passphrase, pass_len);
            memcpy(msg + pass_len, nonce, 16);
            for (size_t i = 0; i < 8; i++)
                msg[pass_len + 16 + i] =
                    (unsigned char)(counter >> (uint64_t)(56 - 8 * i));
            sha256(msg, mlen, digest);
            free(msg);
            size_t n = raw_len - ks_len;
            if (n > 32) n = 32;
            memcpy(ks + ks_len, digest, n);
            ks_len += n;
            counter++;
        }
        char *out = (char *)malloc(raw_len + 1);
        if (out) {
            for (size_t i = 0; i < raw_len; i++)
                out[i] = (char)(cipher[i] ^ ks[i]);
            out[raw_len] = '\0';
        }
        free(ks);
        free(blob);
        return out;
    }
    return NULL;
}
