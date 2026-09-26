/*
 * SPDX-License-Identifier: Apache-2.0
 */
#include "cp/rng.h"

#include <string.h>

#include "cp/platform.h"
#include "cp/secmem.h"
#include "mbedtls/ctr_drbg.h"

static mbedtls_ctr_drbg_context s_drbg;
static bool s_ready;
static uint32_t s_calls;

#define RESEED_EVERY 256u

static int entropy_cb(void *ctx, unsigned char *buf, size_t n)
{
    (void)ctx;
    return cp_plat_entropy(buf, n) == CP_OK ? 0 : -1;
}

int cp_rng_init(void)
{
    if (s_ready) return CP_OK;
    static const char pers[] = "CryptPass DRBG v1";
    mbedtls_ctr_drbg_init(&s_drbg);
    int rc = mbedtls_ctr_drbg_seed(&s_drbg, entropy_cb, NULL, (const unsigned char *)pers, sizeof(pers) - 1);
    if (rc) {
        mbedtls_ctr_drbg_free(&s_drbg);
        return CP_ERR_CRYPTO;
    }
    s_ready = true;
    s_calls = 0;
    return CP_OK;
}

int cp_rng_bytes(void *buf, size_t n)
{
    if (!s_ready) {
        int rc = cp_rng_init();
        if (rc) return rc;
    }
    if (++s_calls % RESEED_EVERY == 0) {
        if (mbedtls_ctr_drbg_reseed(&s_drbg, NULL, 0)) return CP_ERR_CRYPTO;
    }
    uint8_t *p = (uint8_t *)buf;
    while (n > 0) {
        size_t chunk = CP_MIN(n, (size_t)MBEDTLS_CTR_DRBG_MAX_REQUEST);
        if (mbedtls_ctr_drbg_random(&s_drbg, p, chunk)) {
            cp_memzero(buf, (size_t)(p - (uint8_t *)buf));
            return CP_ERR_CRYPTO;
        }
        p += chunk;
        n -= chunk;
    }
    return CP_OK;
}

int cp_rng_uniform(uint32_t bound, uint32_t *out)
{
    if (bound == 0) return CP_ERR_ARG;
    /* Reject values in the biased tail: limit = largest multiple of bound <= 2^32. */
    uint32_t limit = (uint32_t)(0x100000000ull - (0x100000000ull % bound));
    for (int tries = 0; tries < 64; tries++) {
        uint32_t v;
        CP_TRY(cp_rng_bytes(&v, sizeof(v)));
        if (limit == 0 || v < limit) {
            *out = v % bound;
            return CP_OK;
        }
    }
    return CP_ERR_CRYPTO; /* statistically impossible */
}

void cp_rng_mix(const void *data, size_t n)
{
    if (!s_ready || !data || !n) return;
    (void)mbedtls_ctr_drbg_update(&s_drbg, (const unsigned char *)data, CP_MIN(n, (size_t)MBEDTLS_CTR_DRBG_MAX_SEED_INPUT));
}

void cp_rng_shutdown(void)
{
    if (!s_ready) return;
    mbedtls_ctr_drbg_free(&s_drbg);
    s_ready = false;
}
