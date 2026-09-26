/*
 * SPDX-License-Identifier: Apache-2.0
 */
#include "cp/crypto.h"

#include <string.h>

#include "cp/platform.h"
#include "cp/secmem.h"
#include "mbedtls/hkdf.h"
#include "mbedtls/platform_util.h"

#define MB(x) ((x) == 0 ? CP_OK : CP_ERR_CRYPTO)

int cp_sha256(const void *in, size_t n, uint8_t out[32])
{
    return MB(mbedtls_sha256((const unsigned char *)in, n, out, 0));
}

int cp_sha512(const void *in, size_t n, uint8_t out[64])
{
    return MB(mbedtls_sha512((const unsigned char *)in, n, out, 0));
}

int cp_sha256_multi(uint8_t out[32], const void *p1, size_t n1, const void *p2, size_t n2, const void *p3, size_t n3)
{
    mbedtls_sha256_context c;
    mbedtls_sha256_init(&c);
    int rc = mbedtls_sha256_starts(&c, 0);
    if (!rc && p1) rc = mbedtls_sha256_update(&c, (const unsigned char *)p1, n1);
    if (!rc && p2) rc = mbedtls_sha256_update(&c, (const unsigned char *)p2, n2);
    if (!rc && p3) rc = mbedtls_sha256_update(&c, (const unsigned char *)p3, n3);
    if (!rc) rc = mbedtls_sha256_finish(&c, out);
    mbedtls_sha256_free(&c);
    return MB(rc);
}

int cp_sha512_multi(uint8_t out[64], const void *p1, size_t n1, const void *p2, size_t n2, const void *p3, size_t n3)
{
    mbedtls_sha512_context c;
    mbedtls_sha512_init(&c);
    int rc = mbedtls_sha512_starts(&c, 0);
    if (!rc && p1) rc = mbedtls_sha512_update(&c, (const unsigned char *)p1, n1);
    if (!rc && p2) rc = mbedtls_sha512_update(&c, (const unsigned char *)p2, n2);
    if (!rc && p3) rc = mbedtls_sha512_update(&c, (const unsigned char *)p3, n3);
    if (!rc) rc = mbedtls_sha512_finish(&c, out);
    mbedtls_sha512_free(&c);
    return MB(rc);
}

int cp_sha256_start(cp_sha256_ctx *x)
{
    mbedtls_sha256_init(&x->c);
    return MB(mbedtls_sha256_starts(&x->c, 0));
}

int cp_sha256_update(cp_sha256_ctx *x, const void *in, size_t n)
{
    return MB(mbedtls_sha256_update(&x->c, (const unsigned char *)in, n));
}

int cp_sha256_finish(cp_sha256_ctx *x, uint8_t out[32])
{
    int rc = mbedtls_sha256_finish(&x->c, out);
    mbedtls_sha256_free(&x->c);
    return MB(rc);
}

void cp_sha256_free(cp_sha256_ctx *x)
{
    mbedtls_sha256_free(&x->c);
}

int cp_hmac_start(cp_hmac_ctx *x, const uint8_t *key, size_t keylen)
{
    mbedtls_md_init(&x->c);
    x->init = true;
    const mbedtls_md_info_t *info = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    if (!info) return CP_ERR_CRYPTO;
    int rc = mbedtls_md_setup(&x->c, info, 1);
    if (!rc) rc = mbedtls_md_hmac_starts(&x->c, key, keylen);
    if (rc) cp_hmac_free(x);
    return MB(rc);
}

int cp_hmac_update(cp_hmac_ctx *x, const void *in, size_t n)
{
    return MB(mbedtls_md_hmac_update(&x->c, (const unsigned char *)in, n));
}

int cp_hmac_finish(cp_hmac_ctx *x, uint8_t out[32])
{
    int rc = mbedtls_md_hmac_finish(&x->c, out);
    cp_hmac_free(x);
    return MB(rc);
}

void cp_hmac_free(cp_hmac_ctx *x)
{
    if (x->init) {
        mbedtls_md_free(&x->c); /* mbedtls zeroises the HMAC pads */
        x->init = false;
    }
}

int cp_hmac_sha256(const uint8_t *key, size_t keylen, const void *in, size_t n, uint8_t out[32])
{
    const mbedtls_md_info_t *info = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    if (!info) return CP_ERR_CRYPTO;
    return MB(mbedtls_md_hmac(info, key, keylen, (const unsigned char *)in, n, out));
}

int cp_hkdf_sha256(const uint8_t *salt, size_t salt_len, const uint8_t *ikm, size_t ikm_len, const char *info,
                   uint8_t *out, size_t out_len)
{
    const mbedtls_md_info_t *md = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    if (!md) return CP_ERR_CRYPTO;
    return MB(mbedtls_hkdf(md, salt, salt_len, ikm, ikm_len, (const unsigned char *)info, info ? strlen(info) : 0, out,
                           out_len));
}

/* ------------------------------------------------------------------ cipher */

int cp_cipher_start(cp_cipher_ctx *x, cp_cipher_id_t id, bool encrypt, const uint8_t key[32], const uint8_t *iv,
                    size_t iv_len)
{
    memset(x, 0, sizeof(*x));
    x->id = id;
    x->encrypt = encrypt;
    if (id == CP_CIPHER_AES256_CBC) {
        if (iv_len != 16) return CP_ERR_FORMAT;
        mbedtls_aes_init(&x->aes);
        int rc = encrypt ? mbedtls_aes_setkey_enc(&x->aes, key, 256) : mbedtls_aes_setkey_dec(&x->aes, key, 256);
        memcpy(x->iv, iv, 16);
        return MB(rc);
    }
    if (id == CP_CIPHER_CHACHA20) {
        if (iv_len != 12) return CP_ERR_FORMAT;
        mbedtls_chacha20_init(&x->chacha);
        int rc = mbedtls_chacha20_setkey(&x->chacha, key);
        if (!rc) rc = mbedtls_chacha20_starts(&x->chacha, iv, 0);
        return MB(rc);
    }
    return CP_ERR_UNSUPPORTED;
}

int cp_cipher_update(cp_cipher_ctx *x, const uint8_t *in, size_t n, uint8_t *out, size_t *out_len)
{
    *out_len = 0;
    if (x->id == CP_CIPHER_CHACHA20) {
        if (n == 0) return CP_OK;
        int rc = mbedtls_chacha20_update(&x->chacha, n, in, out);
        if (rc) return CP_ERR_CRYPTO;
        *out_len = n;
        return CP_OK;
    }
    size_t produced = 0;
    while (n > 0) {
        size_t take = CP_MIN(n, 16 - x->buf_len);
        /* Decryption holds back one full block so padding can be removed at finish. */
        if (!x->encrypt && x->buf_len == 16) {
            if (mbedtls_aes_crypt_cbc(&x->aes, MBEDTLS_AES_DECRYPT, 16, x->iv, x->buf, out + produced))
                return CP_ERR_CRYPTO;
            produced += 16;
            x->buf_len = 0;
            continue;
        }
        memcpy(x->buf + x->buf_len, in, take);
        x->buf_len += take;
        in += take;
        n -= take;
        if (x->encrypt && x->buf_len == 16) {
            if (mbedtls_aes_crypt_cbc(&x->aes, MBEDTLS_AES_ENCRYPT, 16, x->iv, x->buf, out + produced))
                return CP_ERR_CRYPTO;
            produced += 16;
            x->buf_len = 0;
        }
    }
    *out_len = produced;
    return CP_OK;
}

int cp_cipher_finish(cp_cipher_ctx *x, uint8_t *out, size_t *out_len)
{
    *out_len = 0;
    if (x->id == CP_CIPHER_CHACHA20) return CP_OK;
    if (x->encrypt) {
        uint8_t pad = (uint8_t)(16 - x->buf_len);
        memset(x->buf + x->buf_len, pad, pad);
        if (mbedtls_aes_crypt_cbc(&x->aes, MBEDTLS_AES_ENCRYPT, 16, x->iv, x->buf, out)) return CP_ERR_CRYPTO;
        *out_len = 16;
        return CP_OK;
    }
    if (x->buf_len != 16) return CP_ERR_FORMAT;
    uint8_t blk[16];
    if (mbedtls_aes_crypt_cbc(&x->aes, MBEDTLS_AES_DECRYPT, 16, x->iv, x->buf, blk)) return CP_ERR_CRYPTO;
    uint8_t pad = blk[15];
    int bad = (pad == 0) | (pad > 16);
    for (int i = 0; i < 16; i++) {
        /* check all padding bytes; branch-free over the block */
        int in_pad = (i >= 16 - (pad & 0x1f)) & !bad;
        bad |= in_pad & (blk[i] != pad);
    }
    if (bad) {
        cp_memzero(blk, sizeof(blk));
        return CP_ERR_INTEGRITY;
    }
    memcpy(out, blk, 16u - pad);
    *out_len = 16u - pad;
    cp_memzero(blk, sizeof(blk));
    return CP_OK;
}

void cp_cipher_free(cp_cipher_ctx *x)
{
    if (x->id == CP_CIPHER_AES256_CBC) mbedtls_aes_free(&x->aes);
    if (x->id == CP_CIPHER_CHACHA20) mbedtls_chacha20_free(&x->chacha);
    cp_memzero(x, sizeof(*x));
}

int cp_chacha20_xor(const uint8_t key[32], const uint8_t nonce[12], uint32_t counter, const uint8_t *in, uint8_t *out,
                    size_t n)
{
    if (n == 0) return CP_OK;
    return MB(mbedtls_chacha20_crypt(key, nonce, counter, n, in, out));
}

/* -------------------------------------------------------------------- GCM */

int cp_gcm_start(cp_gcm_ctx *x, bool encrypt, const uint8_t key[32], const uint8_t iv[12], const uint8_t *aad,
                 size_t aad_len)
{
    memset(x, 0, sizeof(*x));
    x->encrypt = encrypt;
    mbedtls_gcm_init(&x->g);
    int rc = mbedtls_gcm_setkey(&x->g, MBEDTLS_CIPHER_ID_AES, key, 256);
    if (!rc) rc = mbedtls_gcm_starts(&x->g, encrypt ? MBEDTLS_GCM_ENCRYPT : MBEDTLS_GCM_DECRYPT, iv, 12);
    if (!rc && aad_len) rc = mbedtls_gcm_update_ad(&x->g, aad, aad_len);
    if (rc) mbedtls_gcm_free(&x->g);
    return MB(rc);
}

int cp_gcm_update(cp_gcm_ctx *x, const uint8_t *in, size_t n, uint8_t *out, size_t *out_len)
{
    *out_len = 0;
    if (n == 0) return CP_OK;
    return MB(mbedtls_gcm_update(&x->g, in, n, out, n + 15, out_len));
}

int cp_gcm_finish(cp_gcm_ctx *x, uint8_t *out, size_t *out_len, uint8_t tag[16])
{
    uint8_t t[16];
    *out_len = 0;
    int rc = mbedtls_gcm_finish(&x->g, out, 16, out_len, t, 16);
    if (rc) return CP_ERR_CRYPTO;
    if (x->encrypt) {
        memcpy(tag, t, 16);
        return CP_OK;
    }
    bool ok = cp_ct_equal(t, tag, 16);
    cp_memzero(t, sizeof(t));
    return ok ? CP_OK : CP_ERR_AUTH;
}

void cp_gcm_free(cp_gcm_ctx *x)
{
    mbedtls_gcm_free(&x->g);
}

/* ------------------------------------------------------------------- misc */

uint32_t cp_crc32(uint32_t crc, const void *buf, size_t n)
{
    /* Bitwise CRC-32 (IEEE 802.3, reflected). Non-cryptographic; used for framing. */
    const uint8_t *p = (const uint8_t *)buf;
    crc = ~crc;
    while (n--) {
        crc ^= *p++;
        for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

int cp_aes256_ecb_rounds(const uint8_t key[32], uint8_t block32[32], uint64_t rounds)
{
    mbedtls_aes_context aes;
    mbedtls_aes_init(&aes);
    int rc = mbedtls_aes_setkey_enc(&aes, key, 256);
    for (uint64_t i = 0; !rc && i < rounds; i++) {
        rc = mbedtls_aes_crypt_ecb(&aes, MBEDTLS_AES_ENCRYPT, block32, block32);
        if (!rc) rc = mbedtls_aes_crypt_ecb(&aes, MBEDTLS_AES_ENCRYPT, block32 + 16, block32 + 16);
        if ((i & 0xFFFF) == 0xFFFF) cp_plat_yield(); /* KeePass files may use millions of rounds */
    }
    mbedtls_aes_free(&aes);
    return MB(rc);
}
