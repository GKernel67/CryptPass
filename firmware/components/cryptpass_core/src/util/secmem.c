/*
 * SPDX-License-Identifier: Apache-2.0
 */
#include "cp/secmem.h"

#include <string.h>

#include "cp/platform.h"
#include "mbedtls/platform_util.h"

void cp_memzero(void *p, size_t n)
{
    if (p && n) mbedtls_platform_zeroize(p, n);
}

bool cp_ct_equal(const void *a, const void *b, size_t n)
{
    const volatile uint8_t *x = (const volatile uint8_t *)a;
    const volatile uint8_t *y = (const volatile uint8_t *)b;
    uint8_t d = 0;
    for (size_t i = 0; i < n; i++) d |= (uint8_t)(x[i] ^ y[i]);
    return d == 0;
}

#if defined(__GNUC__)
#define CP_NOINLINE __attribute__((noinline))
#else
#define CP_NOINLINE
#endif

CP_NOINLINE void cp_burn_stack(size_t bytes)
{
    /* Each recursion level owns a 256-byte frame that is zeroised. The volatile
     * store after the recursive call prevents tail-call optimisation (which
     * would reuse a single frame). */
    volatile uint8_t buf[256];
    mbedtls_platform_zeroize((void *)buf, sizeof(buf));
    if (bytes > sizeof(buf)) cp_burn_stack(bytes - sizeof(buf));
    buf[0] = 0;
}

/* Secure allocations carry a small header with the size so free can wipe. */
typedef struct {
    size_t size;
    uint32_t magic;
    uint32_t pad;
} sec_hdr_t;

#define SEC_MAGIC 0x53454321u
static size_t s_live;

void *cp_secure_alloc(size_t n)
{
    if (n == 0 || n > (1u << 20)) return NULL;
    sec_hdr_t *h = (sec_hdr_t *)cp_plat_alloc_internal(sizeof(sec_hdr_t) + n);
    if (!h) return NULL;
    h->size = n;
    h->magic = SEC_MAGIC;
    h->pad = 0;
    memset(h + 1, 0, n);
    s_live++;
    return h + 1;
}

void cp_secure_free(void *p)
{
    if (!p) return;
    sec_hdr_t *h = ((sec_hdr_t *)p) - 1;
    if (h->magic != SEC_MAGIC) {
        /* Corruption or double free: never touch unknown memory sizes. */
        return;
    }
    mbedtls_platform_zeroize(p, h->size);
    h->magic = 0;
    h->size = 0;
    s_live--;
    cp_plat_free_internal(h);
}

size_t cp_secure_live_allocations(void)
{
    return s_live;
}

void cp_large_free_wipe(void *p, size_t n)
{
    if (!p) return;
    mbedtls_platform_zeroize(p, n);
    cp_plat_free_large(p);
}
