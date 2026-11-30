/* Small symmetric crypto for bada-tide v2 (docs/tide.md): SHA-256, HMAC-SHA-256, ChaCha20.
 * 256-bit keys only: quantum attacks (Grover) leave about 128-bit security. Portable C, host-tested. */
#ifndef IKAROSU_CRYPTO_H
#define IKAROSU_CRYPTO_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t h[8];
    uint64_t len;
    uint8_t buf[64];
    uint32_t n;
} ik_sha256_t;

void ik_sha256_init(ik_sha256_t *c);
void ik_sha256_update(ik_sha256_t *c, const uint8_t *p, size_t n);
void ik_sha256_final(ik_sha256_t *c, uint8_t out[32]);

/* HMAC-SHA-256 over the concatenation of up to three parts (any may be NULL with length 0). */
void ik_hmac(const uint8_t key[32], const uint8_t *a, size_t an, const uint8_t *b, size_t bn,
             const uint8_t *c, size_t cn, uint8_t out[32]);

/* XORs `n` bytes of ChaCha20 keystream (RFC 8439: 32-byte key, 12-byte nonce, block counter from 0). */
void ik_chacha20_xor(const uint8_t key[32], const uint8_t nonce[12], uint8_t *p, size_t n);

/* Constant-time comparison: 1 if equal. */
int ik_equal(const uint8_t *a, const uint8_t *b, size_t n);

#endif
