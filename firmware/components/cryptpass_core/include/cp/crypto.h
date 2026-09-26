/*
 * Thin wrappers around mbedTLS (ESP-IDF bundles mbedTLS 3.6; on ESP32-S3 AES,
 * SHA and GCM use the hardware accelerators). No primitive is implemented here.
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include "cp/cp.h"
#include "mbedtls/aes.h"
#include "mbedtls/chacha20.h"
#include "mbedtls/gcm.h"
#include "mbedtls/md.h"
#include "mbedtls/sha256.h"
#include "mbedtls/sha512.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Hashes ---- */
int cp_sha256(const void *in, size_t n, uint8_t out[32]);
int cp_sha512(const void *in, size_t n, uint8_t out[64]);
/* Hash of several buffers (NULL-terminated list of (ptr,len) pairs). */
int cp_sha256_multi(uint8_t out[32], const void *p1, size_t n1, const void *p2, size_t n2, const void *p3,
                    size_t n3);
int cp_sha512_multi(uint8_t out[64], const void *p1, size_t n1, const void *p2, size_t n2, const void *p3,
                    size_t n3);

typedef struct { mbedtls_sha256_context c; } cp_sha256_ctx;
int cp_sha256_start(cp_sha256_ctx *x);
int cp_sha256_update(cp_sha256_ctx *x, const void *in, size_t n);
int cp_sha256_finish(cp_sha256_ctx *x, uint8_t out[32]); /* also frees */
void cp_sha256_free(cp_sha256_ctx *x);

/* ---- HMAC-SHA256 ---- */
typedef struct { mbedtls_md_context_t c; bool init; } cp_hmac_ctx;
int cp_hmac_start(cp_hmac_ctx *x, const uint8_t *key, size_t keylen);
int cp_hmac_update(cp_hmac_ctx *x, const void *in, size_t n);
int cp_hmac_finish(cp_hmac_ctx *x, uint8_t out[32]); /* also frees */
void cp_hmac_free(cp_hmac_ctx *x);
int cp_hmac_sha256(const uint8_t *key, size_t keylen, const void *in, size_t n, uint8_t out[32]);

/* ---- HKDF-SHA256 (RFC 5869) ---- */
int cp_hkdf_sha256(const uint8_t *salt, size_t salt_len, const uint8_t *ikm, size_t ikm_len, const char *info,
                   uint8_t *out, size_t out_len);

/* ---- Streaming payload cipher: AES-256-CBC/PKCS#7 or ChaCha20 ---- */
typedef enum { CP_CIPHER_AES256_CBC = 1, CP_CIPHER_CHACHA20 = 2 } cp_cipher_id_t;

typedef struct {
    cp_cipher_id_t id;
    bool encrypt;
    mbedtls_aes_context aes;
    mbedtls_chacha20_context chacha;
    uint8_t iv[16];
    uint8_t buf[16]; /* AES partial block (enc) or held-back block (dec) */
    size_t buf_len;
} cp_cipher_ctx;

int cp_cipher_start(cp_cipher_ctx *x, cp_cipher_id_t id, bool encrypt, const uint8_t key[32], const uint8_t *iv,
                    size_t iv_len);
/* Process n input bytes. `out` must hold n + 16 bytes. *out_len receives bytes produced. */
int cp_cipher_update(cp_cipher_ctx *x, const uint8_t *in, size_t n, uint8_t *out, size_t *out_len);
/* Finalise: encryption emits padding (<=16 bytes); decryption validates/strips padding. */
int cp_cipher_finish(cp_cipher_ctx *x, uint8_t *out, size_t *out_len);
void cp_cipher_free(cp_cipher_ctx *x);

/* ---- One-shot ChaCha20 (RFC 7539) XOR, used for inner stream & RAM protection ---- */
int cp_chacha20_xor(const uint8_t key[32], const uint8_t nonce[12], uint32_t counter, const uint8_t *in, uint8_t *out,
                    size_t n);

/* ---- AES-256-GCM streaming (vault wrap layer) ---- */
typedef struct {
    mbedtls_gcm_context g;
    bool encrypt;
} cp_gcm_ctx;
int cp_gcm_start(cp_gcm_ctx *x, bool encrypt, const uint8_t key[32], const uint8_t iv[12], const uint8_t *aad,
                 size_t aad_len);
/* out must hold n + 15 bytes; *out_len receives produced bytes. */
int cp_gcm_update(cp_gcm_ctx *x, const uint8_t *in, size_t n, uint8_t *out, size_t *out_len);
/* Encrypt: writes tag. Decrypt: compares tag in constant time (CP_ERR_AUTH on mismatch).
 * out must hold 16 bytes of trailing output. */
int cp_gcm_finish(cp_gcm_ctx *x, uint8_t *out, size_t *out_len, uint8_t tag[16]);
void cp_gcm_free(cp_gcm_ctx *x);

/* ---- CRC-32 (IEEE, for framing/non-cryptographic integrity) ---- */
uint32_t cp_crc32(uint32_t crc, const void *buf, size_t n);

/* ---- AES-256-ECB single block (AES-KDF only) ---- */
int cp_aes256_ecb_rounds(const uint8_t key[32], uint8_t block32[32], uint64_t rounds);

#ifdef __cplusplus
}
#endif
