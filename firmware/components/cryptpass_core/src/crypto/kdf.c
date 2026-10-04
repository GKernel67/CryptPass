/*
 * SPDX-License-Identifier: Apache-2.0
 */
#include "cp/kdf.h"

#include <string.h>

#include "argon2.h"
#include "cp/crypto.h"
#include "cp/platform.h"
#include "cp/rng.h"
#include "cp/secmem.h"

static int kdf_alloc(uint8_t **memory, size_t bytes)
{
    *memory = (uint8_t *)cp_plat_alloc_large(bytes);
    return *memory ? ARGON2_OK : ARGON2_MEMORY_ALLOCATION_ERROR;
}

static void kdf_free(uint8_t *memory, size_t bytes)
{
    /* argon2 already wiped the memory (FLAG_clear_internal_memory); wipe again defensively. */
    cp_large_free_wipe(memory, bytes);
}

int cp_kdf_composite_password(const char *pw, size_t len, uint8_t out[32])
{
    uint8_t h[32];
    int rc = cp_sha256(pw, len, h);
    if (!rc) rc = cp_sha256(h, sizeof(h), out);
    cp_memzero(h, sizeof(h));
    return rc;
}

int cp_kdf_derive(const cp_kdf_params_t *p, const uint8_t composite[32], uint8_t out_t[32])
{
    if (p->type == CP_KDF_AES) {
        if (p->salt_len != 32 || p->aes_rounds == 0 || p->aes_rounds > 100000000ull) return CP_ERR_UNSUPPORTED;
        uint8_t blk[32];
        memcpy(blk, composite, 32);
        int rc = cp_aes256_ecb_rounds(p->salt, blk, p->aes_rounds);
        if (!rc) rc = cp_sha256(blk, 32, out_t);
        cp_memzero(blk, sizeof(blk));
        return rc;
    }
    if (p->type != CP_KDF_ARGON2D && p->type != CP_KDF_ARGON2ID) return CP_ERR_UNSUPPORTED;
    if (p->memory > CP_MAX_KDF_MEMORY) return CP_ERR_KDF_TOO_LARGE;
    if (p->memory < 8u * 1024u || p->iterations == 0 || p->iterations > 0xFFFFFFFFull || p->parallelism == 0 ||
        p->parallelism > 16 || p->salt_len < 8 || (p->version != 0x10 && p->version != 0x13))
        return CP_ERR_UNSUPPORTED;

    uint8_t pwd[32];
    memcpy(pwd, composite, 32); /* argon2 may clear its input; keep caller's copy intact */
    argon2_context ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.out = out_t;
    ctx.outlen = 32;
    ctx.pwd = pwd;
    ctx.pwdlen = 32;
    ctx.salt = (uint8_t *)p->salt;
    ctx.saltlen = p->salt_len;
    ctx.t_cost = (uint32_t)p->iterations;
    ctx.m_cost = (uint32_t)(p->memory / 1024u);
    ctx.lanes = p->parallelism;
    ctx.threads = 1; /* sequential computation gives identical output */
    ctx.version = p->version;
    ctx.allocate_cbk = kdf_alloc;
    ctx.free_cbk = kdf_free;
    ctx.flags = ARGON2_FLAG_CLEAR_PASSWORD;
    int ar = argon2_ctx(&ctx, p->type == CP_KDF_ARGON2D ? Argon2_d : Argon2_id);
    cp_memzero(pwd, sizeof(pwd));
    cp_memzero(&ctx, sizeof(ctx));
    if (ar == ARGON2_MEMORY_ALLOCATION_ERROR) return CP_ERR_NOMEM;
    return ar == ARGON2_OK ? CP_OK : CP_ERR_CRYPTO;
}

int cp_kdf_default_params(cp_kdf_params_t *p, cp_kdf_type_t type)
{
    memset(p, 0, sizeof(*p));
    p->type = type;
    p->salt_len = 32;
    CP_TRY(cp_rng_bytes(p->salt, 32));
    if (type == CP_KDF_AES) {
        p->aes_rounds = 200000;
    } else {
        p->memory = CP_KDF_DEFAULT_MEMORY; /* ESP32-S3: 4 MiB, fits PSRAM with margin (ARCHITECTURE §7) */
        p->iterations = 4;
        p->parallelism = 1;
        p->version = 0x13;
    }
    return CP_OK;
}

int cp_kdf_calibrate(cp_kdf_params_t *p, uint32_t target_ms)
{
    /* Measure one run with the minimum cost, then scale linearly. */
    uint8_t in[32] = {0}, out[32];
    cp_kdf_params_t t = *p;
    if (t.type == CP_KDF_AES)
        t.aes_rounds = 20000;
    else
        t.iterations = 1;
    uint32_t start = cp_plat_millis();
    int rc = cp_kdf_derive(&t, in, out);
    uint32_t elapsed = cp_plat_millis() - start;
    cp_memzero(out, sizeof(out));
    if (rc) return rc;
    if (elapsed == 0) elapsed = 1;
    if (t.type == CP_KDF_AES) {
        uint64_t r = (uint64_t)t.aes_rounds * target_ms / elapsed;
        p->aes_rounds = CP_MAX(r, 60000ull);
    } else {
        uint64_t it = (uint64_t)target_ms / elapsed;
        p->iterations = CP_MIN(CP_MAX(it, 2ull), 1000ull);
    }
    return CP_OK;
}

bool cp_kdf_params_equal(const cp_kdf_params_t *a, const cp_kdf_params_t *b)
{
    if (a->type != b->type || a->salt_len != b->salt_len || memcmp(a->salt, b->salt, a->salt_len)) return false;
    if (a->type == CP_KDF_AES) return a->aes_rounds == b->aes_rounds;
    return a->memory == b->memory && a->iterations == b->iterations && a->parallelism == b->parallelism &&
           a->version == b->version;
}
