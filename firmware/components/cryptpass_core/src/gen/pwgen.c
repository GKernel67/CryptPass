/*
 * SPDX-License-Identifier: Apache-2.0
 */
#include <string.h>

#include "cp/pwgen.h"
#include "cp/rng.h"
#include "cp/secmem.h"

static const char UPPER[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";
static const char LOWER[] = "abcdefghijklmnopqrstuvwxyz";
static const char DIGITS[] = "0123456789";
static const char SYMBOLS[] = "!\"#$%&'()*+,-./:;<=>?@[\\]^_`{|}~";
static const char AMBIGUOUS[] = "0O1lI|`'\"";

void cp_pwgen_defaults(cp_pwgen_opts_t *o)
{
    o->length = 20;
    o->upper = o->lower = o->digits = o->symbols = true;
    o->exclude_ambiguous = true;
}

/* Build the class pools; returns number of classes. */
static int build(const cp_pwgen_opts_t *o, char pools[4][40], int lens[4])
{
    const char *src[4] = {o->upper ? UPPER : NULL, o->lower ? LOWER : NULL, o->digits ? DIGITS : NULL,
                          o->symbols ? SYMBOLS : NULL};
    int n = 0;
    for (int i = 0; i < 4; i++) {
        if (!src[i]) continue;
        int l = 0;
        for (const char *p = src[i]; *p; p++)
            if (!o->exclude_ambiguous || !strchr(AMBIGUOUS, *p)) pools[n][l++] = *p;
        pools[n][l] = 0;
        lens[n] = l;
        n++;
    }
    return n;
}

int cp_pwgen_pool_size(const cp_pwgen_opts_t *o)
{
    char pools[4][40];
    int lens[4];
    int n = build(o, pools, lens), t = 0;
    for (int i = 0; i < n; i++) t += lens[i];
    return t;
}

uint32_t cp_log2_x100(uint32_t v)
{
    if (v == 0) return 0;
    /* integer part */
    uint32_t ip = 0;
    while ((v >> (ip + 1)) != 0) ip++;
    /* fractional part via 16.16 fixed-point squaring */
    uint64_t x = ((uint64_t)v << 16) >> ip; /* in [1,2) as 16.16 */
    uint32_t frac = 0;
    for (int i = 0; i < 10; i++) {
        x = (x * x) >> 16;
        frac <<= 1;
        if (x >= (2u << 16)) {
            x >>= 1;
            frac |= 1;
        }
    }
    return ip * 100 + (frac * 100) / 1024;
}

int cp_pwgen_entropy_bits(const cp_pwgen_opts_t *o)
{
    int pool = cp_pwgen_pool_size(o);
    if (pool < 2) return 0;
    return (int)((uint32_t)o->length * cp_log2_x100((uint32_t)pool) / 100);
}

int cp_pwgen_generate(const cp_pwgen_opts_t *o, char *out, size_t cap)
{
    if (o->length < CP_PWGEN_MIN || o->length > CP_PWGEN_MAX || cap < (size_t)o->length + 1) return CP_ERR_ARG;
    char pools[4][40];
    int lens[4];
    int n = build(o, pools, lens);
    if (n == 0 || n > o->length) return CP_ERR_ARG;
    char all[160];
    int total = 0;
    for (int i = 0; i < n; i++) {
        memcpy(all + total, pools[i], (size_t)lens[i]);
        total += lens[i];
    }
    /* Uniform over all strings of the pool that contain every selected class
     * (rejection of whole candidates keeps the distribution uniform). */
    for (int attempt = 0; attempt < 1000; attempt++) {
        bool seen[4] = {false, false, false, false};
        for (int i = 0; i < o->length; i++) {
            uint32_t r;
            int rc = cp_rng_uniform((uint32_t)total, &r);
            if (rc) {
                cp_memzero(out, cap);
                return rc;
            }
            out[i] = all[r];
            int acc = 0;
            for (int c = 0; c < n; c++) {
                if ((int)r < acc + lens[c]) {
                    seen[c] = true;
                    break;
                }
                acc += lens[c];
            }
        }
        out[o->length] = 0;
        bool ok = true;
        for (int c = 0; c < n; c++) ok &= seen[c];
        if (ok) {
            cp_memzero(all, sizeof(all));
            return CP_OK;
        }
    }
    cp_memzero(out, cap);
    return CP_ERR_CRYPTO;
}
