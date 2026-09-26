/*
 * SPDX-License-Identifier: Apache-2.0
 */
#include "cp/quickunlock.h"

#include <string.h>

#include "cp/crypto.h"
#include "cp/platform.h"
#include "cp/rng.h"
#include "cp/secmem.h"

#define QU_MAGIC 0x51554E31u /* "QUN1" */

typedef struct {
    uint32_t magic;
    uint8_t attempts_left;
    uint8_t pad[3];
    uint64_t generation;
    uint8_t salt[16];
    uint8_t iv[12];
    uint8_t ct[32];
    uint8_t tag[16];
    uint32_t crc;
} qu_blob_t;

static qu_blob_t *blob(void)
{
    size_t len = 0;
    void *p = cp_plat_retained_mem(&len);
    return (p && len >= sizeof(qu_blob_t)) ? (qu_blob_t *)p : NULL;
}

static bool blob_valid(const qu_blob_t *b)
{
    return b && b->magic == QU_MAGIC && b->attempts_left > 0 && b->attempts_left <= CP_QU_MAX_ATTEMPTS &&
           b->crc == cp_crc32(0, b, offsetof(qu_blob_t, crc));
}

static void blob_seal(qu_blob_t *b)
{
    b->crc = cp_crc32(0, b, offsetof(qu_blob_t, crc));
}

bool cp_qu_available(void)
{
    uint8_t out[32];
    int rc = cp_plat_device_hmac((const uint8_t *)"probe", 5, out);
    cp_memzero(out, sizeof(out));
    return rc == CP_OK && blob() != NULL;
}

bool cp_qu_armed(void)
{
    return blob_valid(blob());
}

uint8_t cp_qu_attempts_left(void)
{
    qu_blob_t *b = blob();
    return blob_valid(b) ? b->attempts_left : 0;
}

void cp_qu_disarm(void)
{
    qu_blob_t *b = blob();
    if (b) cp_memzero(b, sizeof(*b));
}

static int pin_key(const char *pin, size_t len, const uint8_t salt[16], uint8_t key[32])
{
    uint8_t msg[6 + 16 + CP_QU_PIN_MAX], h[32];
    if (len < CP_QU_PIN_MIN || len > CP_QU_PIN_MAX) return CP_ERR_ARG;
    memcpy(msg, "CPPIN1", 6);
    memcpy(msg + 6, salt, 16);
    memcpy(msg + 22, pin, len);
    int rc = cp_plat_device_hmac(msg, 22 + len, h);
    if (!rc) rc = cp_hkdf_sha256(salt, 16, h, 32, "cryptpass-pin-v1", key, 32);
    cp_memzero(msg, sizeof(msg));
    cp_memzero(h, sizeof(h));
    return rc;
}

int cp_qu_arm(const char *pin, size_t len, const uint8_t T[32], uint64_t vault_generation)
{
    qu_blob_t *b = blob();
    if (!b) return CP_ERR_UNSUPPORTED;
    qu_blob_t nb;
    memset(&nb, 0, sizeof(nb));
    nb.magic = QU_MAGIC;
    nb.attempts_left = CP_QU_MAX_ATTEMPTS;
    nb.generation = vault_generation;
    uint8_t key[32];
    int rc = cp_rng_bytes(nb.salt, 16);
    if (!rc) rc = cp_rng_bytes(nb.iv, 12);
    if (!rc) rc = pin_key(pin, len, nb.salt, key);
    cp_gcm_ctx g;
    size_t ol = 0, fl = 0;
    uint8_t aad[8];
    cp_wr64(aad, vault_generation);
    if (!rc) rc = cp_gcm_start(&g, true, key, nb.iv, aad, sizeof(aad));
    if (!rc) {
        rc = cp_gcm_update(&g, T, 32, nb.ct, &ol);
        uint8_t tail[16];
        if (!rc) rc = cp_gcm_finish(&g, tail, &fl, nb.tag);
        cp_gcm_free(&g);
        if (!rc && ol + fl != 32) rc = CP_ERR_CRYPTO; /* GCM on 32 bytes emits 32 in update+finish */
        if (!rc && fl) memcpy(nb.ct + ol, tail, fl);
        cp_memzero(tail, sizeof(tail));
    }
    cp_memzero(key, sizeof(key));
    if (rc) {
        cp_memzero(&nb, sizeof(nb));
        return rc;
    }
    blob_seal(&nb);
    memcpy(b, &nb, sizeof(nb));
    cp_memzero(&nb, sizeof(nb));
    return CP_OK;
}

int cp_qu_unlock(const char *pin, size_t len, uint8_t T[32])
{
    qu_blob_t *b = blob();
    if (!blob_valid(b)) return CP_ERR_STATE;
    /* Consume the attempt first (retained memory write is immediate). */
    b->attempts_left--;
    blob_seal(b);
    uint8_t key[32], out[32 + 16], tail[16];
    size_t ol = 0, fl = 0;
    uint8_t aad[8];
    cp_wr64(aad, b->generation);
    cp_gcm_ctx g;
    int rc = pin_key(pin, len, b->salt, key);
    if (!rc) rc = cp_gcm_start(&g, false, key, b->iv, aad, sizeof(aad));
    if (!rc) {
        rc = cp_gcm_update(&g, b->ct, 32, out, &ol);
        if (!rc) rc = cp_gcm_finish(&g, tail, &fl, b->tag);
        cp_gcm_free(&g);
        if (!rc && fl) memcpy(out + ol, tail, fl);
    }
    cp_memzero(key, sizeof(key));
    cp_memzero(tail, sizeof(tail));
    if (rc == CP_OK && ol + fl == 32) {
        memcpy(T, out, 32);
        b->attempts_left = CP_QU_MAX_ATTEMPTS;
        blob_seal(b);
    } else {
        if (rc == CP_OK) rc = CP_ERR_CRYPTO;
        if (b->attempts_left == 0) cp_qu_disarm();
    }
    cp_memzero(out, sizeof(out));
    return rc;
}
