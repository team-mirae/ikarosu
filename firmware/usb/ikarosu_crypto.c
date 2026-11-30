/* SHA-256 (FIPS 180-4), HMAC-SHA-256 (RFC 2104), ChaCha20 (RFC 8439). Written for size, not speed.
 * Test vectors: recovery/tests/run_tests.py (crypto). */
#include "ikarosu_crypto.h"

#include <string.h>

static const uint32_t K256[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

static uint32_t ror(uint32_t x, unsigned n) { return (x >> n) | (x << (32 - n)); }

static void sha256_block(uint32_t h[8], const uint8_t *p) {
    uint32_t w[16], s[8];
    for (int i = 0; i < 16; i++)
        w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 | (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
    memcpy(s, h, sizeof s);
    for (int i = 0; i < 64; i++) {
        if (i >= 16) {
            uint32_t a = w[(i + 1) & 15], b = w[(i + 14) & 15];
            w[i & 15] += (ror(a, 7) ^ ror(a, 18) ^ (a >> 3)) + w[(i + 9) & 15] + (ror(b, 17) ^ ror(b, 19) ^ (b >> 10));
        }
        uint32_t t1 = s[7] + (ror(s[4], 6) ^ ror(s[4], 11) ^ ror(s[4], 25)) + ((s[4] & s[5]) ^ (~s[4] & s[6])) +
                      K256[i] + w[i & 15];
        uint32_t t2 = (ror(s[0], 2) ^ ror(s[0], 13) ^ ror(s[0], 22)) + ((s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]));
        memmove(s + 1, s, 7 * sizeof s[0]);
        s[4] += t1;
        s[0] = t1 + t2;
    }
    for (int i = 0; i < 8; i++) h[i] += s[i];
}

void ik_sha256_init(ik_sha256_t *c) {
    static const uint32_t iv[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                   0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    memcpy(c->h, iv, sizeof iv);
    c->len = 0;
    c->n = 0;
}

void ik_sha256_update(ik_sha256_t *c, const uint8_t *p, size_t n) {
    c->len += n;
    while (n--) {
        c->buf[c->n++] = *p++;
        if (c->n == 64) {
            sha256_block(c->h, c->buf);
            c->n = 0;
        }
    }
}

void ik_sha256_final(ik_sha256_t *c, uint8_t out[32]) {
    uint64_t bits = c->len * 8;
    uint8_t pad = 0x80;
    ik_sha256_update(c, &pad, 1);
    pad = 0;
    while (c->n != 56) ik_sha256_update(c, &pad, 1);
    for (int i = 7; i >= 0; i--) {
        uint8_t b = (uint8_t)(bits >> (8 * i));
        ik_sha256_update(c, &b, 1);
    }
    for (int i = 0; i < 8; i++) {
        out[4 * i] = (uint8_t)(c->h[i] >> 24);
        out[4 * i + 1] = (uint8_t)(c->h[i] >> 16);
        out[4 * i + 2] = (uint8_t)(c->h[i] >> 8);
        out[4 * i + 3] = (uint8_t)c->h[i];
    }
}

void ik_hmac(const uint8_t key[32], const uint8_t *a, size_t an, const uint8_t *b, size_t bn,
             const uint8_t *c, size_t cn, uint8_t out[32]) {
    uint8_t pad[64];
    ik_sha256_t s;
    memset(pad, 0x36, 64);
    for (int i = 0; i < 32; i++) pad[i] ^= key[i];
    ik_sha256_init(&s);
    ik_sha256_update(&s, pad, 64);
    if (an) ik_sha256_update(&s, a, an);
    if (bn) ik_sha256_update(&s, b, bn);
    if (cn) ik_sha256_update(&s, c, cn);
    ik_sha256_final(&s, out);
    for (int i = 0; i < 64; i++) pad[i] ^= 0x36 ^ 0x5c;
    ik_sha256_init(&s);
    ik_sha256_update(&s, pad, 64);
    ik_sha256_update(&s, out, 32);
    ik_sha256_final(&s, out);
    memset(pad, 0, sizeof pad);
}

static uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* Quarter-round lanes, two rounds per pass: columns then diagonals (a b c d as nibbles). */
static const uint16_t QI[8] = {0x048c, 0x159d, 0x26ae, 0x37bf, 0x05af, 0x16bc, 0x278d, 0x349e};

void ik_chacha20_xor(const uint8_t key[32], const uint8_t nonce[12], uint8_t *p, size_t n) {
    uint32_t in[16], x[16];
    in[0] = 0x61707865; in[1] = 0x3320646e; in[2] = 0x79622d32; in[3] = 0x6b206574;
    for (int i = 0; i < 8; i++) in[4 + i] = le32(key + 4 * i);
    in[12] = 0;
    for (int i = 0; i < 3; i++) in[13 + i] = le32(nonce + 4 * i);
    while (n) {
        memcpy(x, in, sizeof x);
        for (int i = 0; i < 80; i++) {
            unsigned q = QI[i & 7];
            uint32_t *a = &x[q >> 12], *b = &x[(q >> 8) & 15], *c = &x[(q >> 4) & 15], *d = &x[q & 15];
            for (int j = 0; j < 2; j++) {
                *a += *b; *d = ror(*d ^ *a, j ? 24 : 16);
                *c += *d; *b = ror(*b ^ *c, j ? 25 : 20);
            }
        }
        for (int i = 0; i < 64 && n; i++, n--) {
            uint32_t w = x[i / 4] + in[i / 4];
            *p++ ^= (uint8_t)(w >> (8 * (i % 4)));
        }
        in[12]++;
    }
}

int ik_equal(const uint8_t *a, const uint8_t *b, size_t n) {
    uint8_t d = 0;
    for (size_t i = 0; i < n; i++) d |= a[i] ^ b[i];
    return d == 0;
}
