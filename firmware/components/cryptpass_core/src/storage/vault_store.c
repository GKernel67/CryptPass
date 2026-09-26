/*
 * A/B vault slots with a device-bound AES-256-GCM wrap around KDBX 4.
 *
 *   W   = HKDF-SHA256(salt = wrap_salt, ikm = HMAC_eFuse("CPWRAP1" || wrap_salt || T), "cryptpass-wrap-v1")
 *         (or ikm = T when no device key is provisioned — development units)
 *   KCV = HMAC-SHA256(W, "CPWRAP-KCV")[0:16]
 *   payload = AES-256-GCM(W, iv, aad = header[0:12] || header[20:136]) of the KDBX file
 *
 * T is the KDBX transformed key (Argon2/AES-KDF output), so every password
 * guess costs a full KDF before the device HMAC can even be queried; there is
 * no cheaper oracle than KDBX itself.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "cp/vault_store.h"

#include <string.h>

#include "cp/crypto.h"
#include "cp/rng.h"
#include "cp/secmem.h"

int cp_vs_test_stop_after_step = 0;

#define PAGE 4096u
#define HDR_LEN 208u
#define HDR_WRITE 256u
#define AAD_LEN (12u + (136u - 20u))

/* -------------------------------------------------------------- header */

static void hdr_serialise(const cp_slot_info_t *s, uint8_t h[HDR_WRITE])
{
    memset(h, 0xFF, HDR_WRITE);
    memset(h, 0, HDR_LEN);
    memcpy(h, CP_VS_MAGIC, 8);
    cp_wr16(h + 8, CP_VS_VERSION);
    cp_wr16(h + 10, 0);
    cp_wr64(h + 12, s->generation);
    h[20] = (uint8_t)s->binding;
    h[21] = (uint8_t)s->kdf.type;
    cp_wr32(h + 24, s->kdf.version);
    cp_wr64(h + 28, s->kdf.memory);
    cp_wr64(h + 36, s->kdf.iterations);
    cp_wr32(h + 44, s->kdf.parallelism);
    cp_wr64(h + 48, s->kdf.aes_rounds);
    cp_wr32(h + 56, s->kdf.salt_len);
    memcpy(h + 60, s->kdf.salt, 32);
    memcpy(h + 92, s->wrap_salt, 32);
    memcpy(h + 124, s->iv, 12);
    memcpy(h + 136, s->kcv, 16);
    cp_wr32(h + 152, s->payload_len);
    memcpy(h + 156, s->payload_sha, 32);
    memcpy(h + 188, s->tag, 16);
    cp_wr32(h + 204, cp_crc32(0, h, 204));
}

static bool hdr_parse(const uint8_t *h, cp_slot_info_t *s, uint32_t slot_size)
{
    memset(s, 0, sizeof(*s));
    if (memcmp(h, CP_VS_MAGIC, 8) || cp_rd16(h + 8) != CP_VS_VERSION) return false;
    if (cp_rd32(h + 204) != cp_crc32(0, h, 204)) return false;
    s->generation = cp_rd64(h + 12);
    s->binding = (cp_binding_t)h[20];
    s->kdf.type = (cp_kdf_type_t)h[21];
    s->kdf.version = cp_rd32(h + 24);
    s->kdf.memory = cp_rd64(h + 28);
    s->kdf.iterations = cp_rd64(h + 36);
    s->kdf.parallelism = cp_rd32(h + 44);
    s->kdf.aes_rounds = cp_rd64(h + 48);
    s->kdf.salt_len = cp_rd32(h + 56);
    memcpy(s->kdf.salt, h + 60, 32);
    memcpy(s->wrap_salt, h + 92, 32);
    memcpy(s->iv, h + 124, 12);
    memcpy(s->kcv, h + 136, 16);
    s->payload_len = cp_rd32(h + 152);
    memcpy(s->payload_sha, h + 156, 32);
    memcpy(s->tag, h + 188, 16);
    if (s->binding > CP_BIND_HMAC_EFUSE || s->kdf.salt_len > 32 || s->kdf.type == CP_KDF_NONE ||
        s->kdf.type > CP_KDF_ARGON2ID)
        return false;
    if (s->payload_len == 0 || s->payload_len > slot_size - CP_VS_HDR_SIZE) return false;
    s->valid = true;
    return true;
}

static void make_aad(const cp_slot_info_t *s, uint8_t aad[AAD_LEN])
{
    uint8_t h[HDR_WRITE];
    hdr_serialise(s, h);
    memcpy(aad, h, 12);
    memcpy(aad + 12, h + 20, 136 - 20);
}

/* ----------------------------------------------------------------- keys */

static int wrap_key(const cp_slot_info_t *s, const uint8_t T[32], uint8_t W[32])
{
    int rc;
    if (s->binding == CP_BIND_HMAC_EFUSE) {
        uint8_t msg[7 + 32 + 32], b[32];
        memcpy(msg, "CPWRAP1", 7);
        memcpy(msg + 7, s->wrap_salt, 32);
        memcpy(msg + 39, T, 32);
        rc = cp_plat_device_hmac(msg, sizeof(msg), b);
        if (!rc) rc = cp_hkdf_sha256(s->wrap_salt, 32, b, 32, "cryptpass-wrap-v1", W, 32);
        cp_memzero(msg, sizeof(msg));
        cp_memzero(b, sizeof(b));
        return rc;
    }
    return cp_hkdf_sha256(s->wrap_salt, 32, T, 32, "cryptpass-wrap-v1-unbound", W, 32);
}

static int kcv_of(const uint8_t W[32], uint8_t kcv[16])
{
    uint8_t m[32];
    CP_TRY(cp_hmac_sha256(W, 32, "CPWRAP-KCV", 10, m));
    memcpy(kcv, m, 16);
    cp_memzero(m, sizeof(m));
    return CP_OK;
}

/* ------------------------------------------------------------------ init */

static uint32_t slot_base(const cp_vault_store_t *vs, int slot)
{
    return (uint32_t)slot * vs->slot_size;
}

static int payload_sha_ok(cp_vault_store_t *vs, int slot, bool *ok)
{
    cp_slot_info_t *s = &vs->slot[slot];
    uint8_t *buf = (uint8_t *)cp_plat_alloc_large(PAGE);
    if (!buf) return CP_ERR_NOMEM;
    cp_sha256_ctx h;
    int rc = cp_sha256_start(&h);
    for (uint32_t off = 0; !rc && off < s->payload_len; off += PAGE) {
        uint32_t n = CP_MIN(PAGE, s->payload_len - off);
        rc = vs->bdev->read(vs->bdev->ctx, slot_base(vs, slot) + CP_VS_HDR_SIZE + off, buf, n);
        if (!rc) rc = cp_sha256_update(&h, buf, n);
    }
    uint8_t d[32];
    if (!rc) rc = cp_sha256_finish(&h, d);
    else cp_sha256_free(&h);
    cp_plat_free_large(buf);
    if (rc) return rc;
    *ok = cp_ct_equal(d, s->payload_sha, 32);
    return CP_OK;
}

static void choose_active(cp_vault_store_t *vs)
{
    int best = -1;
    for (int i = 0; i < 2; i++) {
        if (!vs->slot[i].valid || !vs->slot[i].payload_ok) continue;
        if (best < 0 || vs->slot[i].generation > vs->slot[best].generation) best = i;
    }
    vs->active = best;
    /* recovered: some slot with a higher generation exists but is unusable */
    vs->recovered = false;
    for (int i = 0; i < 2; i++)
        if (vs->slot[i].valid && !vs->slot[i].payload_ok && (best < 0 || vs->slot[i].generation > vs->slot[best].generation))
            vs->recovered = true;
}

int cp_vs_init(cp_vault_store_t *vs, cp_bdev_t *bdev)
{
    memset(vs, 0, sizeof(*vs));
    vs->bdev = bdev;
    vs->slot_size = bdev->size / 2;
    vs->slot_size -= vs->slot_size % bdev->erase_size;
    vs->active = -1;
    if (vs->slot_size < 2 * CP_VS_HDR_SIZE) return CP_ERR_ARG;
    uint8_t h[HDR_WRITE];
    for (int i = 0; i < 2; i++) {
        CP_TRY(bdev->read(bdev->ctx, slot_base(vs, i), h, sizeof(h)));
        if (hdr_parse(h, &vs->slot[i], vs->slot_size)) {
            bool ok = false;
            CP_TRY(payload_sha_ok(vs, i, &ok));
            vs->slot[i].payload_ok = ok;
        }
    }
    choose_active(vs);
    return CP_OK;
}

bool cp_vs_has_vault(const cp_vault_store_t *vs)
{
    return vs->active >= 0;
}

int cp_vs_previous_slot(const cp_vault_store_t *vs)
{
    if (vs->active < 0) return -1;
    int o = 1 - vs->active;
    return (vs->slot[o].valid && vs->slot[o].payload_ok) ? o : -1;
}

int cp_vs_derive_t(const cp_vault_store_t *vs, int slot, const char *pw, size_t pw_len, uint8_t T[32])
{
    if (slot < 0 || slot > 1 || !vs->slot[slot].valid) return CP_ERR_STATE;
    uint8_t comp[32];
    int rc = cp_kdf_composite_password(pw, pw_len, comp);
    if (!rc) rc = cp_kdf_derive(&vs->slot[slot].kdf, comp, T);
    cp_memzero(comp, sizeof(comp));
    return rc;
}

int cp_vs_check_key(const cp_vault_store_t *vs, int slot, const uint8_t T[32])
{
    if (slot < 0 || slot > 1 || !vs->slot[slot].valid) return CP_ERR_STATE;
    uint8_t W[32], kcv[16];
    int rc = wrap_key(&vs->slot[slot], T, W);
    if (!rc) rc = kcv_of(W, kcv);
    if (!rc && !cp_ct_equal(kcv, vs->slot[slot].kcv, 16)) rc = CP_ERR_AUTH;
    cp_memzero(W, sizeof(W));
    cp_memzero(kcv, sizeof(kcv));
    return rc;
}

/* ------------------------------------------------------------ slot reader */

typedef struct {
    cp_bdev_t *bdev;
    uint32_t base;       /* absolute offset of payload */
    uint32_t len, pos;   /* ciphertext length / position */
    cp_gcm_ctx gcm;
    bool gcm_init;
    uint8_t *cbuf;       /* PAGE */
    uint8_t *pbuf;       /* PAGE + 32 decrypted */
    size_t p_have, p_pos;
    uint8_t tag[16];
    bool finished;
    int err;
} slot_rd_t;

static int srd_fill(slot_rd_t *r)
{
    if (r->pos >= r->len) {
        if (!r->finished) {
            size_t fl = 0;
            r->finished = true;
            int rc = cp_gcm_finish(&r->gcm, r->pbuf, &fl, r->tag);
            if (rc) return rc == CP_ERR_AUTH ? CP_ERR_INTEGRITY : rc;
            r->p_have = fl;
            r->p_pos = 0;
        }
        return CP_OK;
    }
    uint32_t n = CP_MIN(PAGE, r->len - r->pos);
    CP_TRY(r->bdev->read(r->bdev->ctx, r->base + r->pos, r->cbuf, n));
    r->pos += n;
    size_t ol = 0;
    CP_TRY(cp_gcm_update(&r->gcm, r->cbuf, n, r->pbuf, &ol));
    r->p_have = ol;
    r->p_pos = 0;
    return CP_OK;
}

static int srd_read(void *ctx, uint8_t *buf, size_t n, size_t *got)
{
    slot_rd_t *r = (slot_rd_t *)ctx;
    *got = 0;
    while (*got < n) {
        if (r->p_pos == r->p_have) {
            if (r->finished && r->pos >= r->len) break;
            int rc = srd_fill(r);
            if (rc) {
                r->err = rc;
                return rc;
            }
            continue;
        }
        size_t take = CP_MIN(n - *got, r->p_have - r->p_pos);
        memcpy(buf + *got, r->pbuf + r->p_pos, take);
        r->p_pos += take;
        *got += take;
    }
    return CP_OK;
}

/* Drain to the end so the GCM tag is verified. */
static int srd_finish(slot_rd_t *r)
{
    uint8_t tmp[64];
    size_t got;
    do {
        CP_TRY(srd_read(r, tmp, sizeof(tmp), &got));
        if (got) return CP_ERR_FORMAT; /* trailing data after KDBX */
    } while (got);
    return r->finished ? CP_OK : CP_ERR_FORMAT;
}

static void srd_free(slot_rd_t *r)
{
    if (r->gcm_init) cp_gcm_free(&r->gcm);
    cp_large_free_wipe(r->cbuf, PAGE);
    cp_large_free_wipe(r->pbuf, PAGE + 32);
    cp_memzero(r, sizeof(*r));
}

static int srd_start(slot_rd_t *r, cp_vault_store_t *vs, int slot, const cp_slot_info_t *info, const uint8_t T[32])
{
    memset(r, 0, sizeof(*r));
    r->bdev = vs->bdev;
    r->base = slot_base(vs, slot) + CP_VS_HDR_SIZE;
    r->len = info->payload_len;
    memcpy(r->tag, info->tag, 16);
    r->cbuf = (uint8_t *)cp_plat_alloc_large(PAGE);
    r->pbuf = (uint8_t *)cp_plat_alloc_large(PAGE + 32);
    if (!r->cbuf || !r->pbuf) return CP_ERR_NOMEM;
    uint8_t W[32], kcv[16], aad[AAD_LEN];
    int rc = wrap_key(info, T, W);
    if (!rc) rc = kcv_of(W, kcv);
    if (!rc && !cp_ct_equal(kcv, info->kcv, 16)) rc = CP_ERR_AUTH;
    make_aad(info, aad);
    if (!rc) rc = cp_gcm_start(&r->gcm, false, W, info->iv, aad, sizeof(aad));
    if (!rc) r->gcm_init = true;
    cp_memzero(W, sizeof(W));
    return rc;
}

static int open_with_info(cp_vault_store_t *vs, int slot, const cp_slot_info_t *info, const uint8_t T[32], cp_db_t *db)
{
    slot_rd_t r;
    cp_kdbx_header_t h;
    memset(&h, 0, sizeof(h));
    int rc = srd_start(&r, vs, slot, info, T);
    cp_reader_t rd = {srd_read, &r};
    if (!rc) rc = cp_kdbx_read_header(&rd, &h);
    if (!rc && !cp_kdf_params_equal(&h.kdf, &info->kdf)) rc = CP_ERR_INTEGRITY;
    if (!rc) rc = cp_kdbx_read_body(&rd, &h, T, db);
    if (!rc) rc = srd_finish(&r);
    if (rc == CP_OK && r.err) rc = r.err;
    cp_kdbx_header_free(&h);
    srd_free(&r);
    return rc;
}

int cp_vs_open(cp_vault_store_t *vs, int slot, const uint8_t T[32], cp_db_t *db)
{
    if (slot < 0 || slot > 1 || !vs->slot[slot].valid) return CP_ERR_STATE;
    return open_with_info(vs, slot, &vs->slot[slot], T, db);
}

/* ------------------------------------------------------------ slot writer */

typedef struct {
    cp_bdev_t *bdev;
    uint32_t base;      /* absolute payload offset */
    uint32_t limit;     /* max payload bytes */
    uint32_t erased_to; /* payload bytes erased so far (relative) */
    uint32_t pos;       /* payload bytes written (relative) */
    cp_gcm_ctx gcm;
    bool gcm_init;
    cp_sha256_ctx sha;
    uint8_t *page;      /* PAGE buffer of ciphertext */
    size_t page_len;
    uint8_t *ebuf;      /* PAGE + 16 */
} slot_wr_t;

static int swr_flush_page(slot_wr_t *w, bool final)
{
    if (!w->page_len) return CP_OK;
    size_t n = w->page_len;
    if (final) {
        size_t pad = (16 - (n % 16)) % 16; /* flash-encryption writes are 16-byte aligned */
        memset(w->page + n, 0xFF, pad);
        n += pad;
    }
    if (w->pos + n > w->limit) return CP_ERR_LIMIT;
    while (w->pos + n > w->erased_to) {
        uint32_t chunk = CP_MAX(w->bdev->erase_size, 64u * 1024u);
        chunk -= chunk % w->bdev->erase_size;
        if (w->erased_to + chunk > w->limit) chunk = w->limit - w->erased_to;
        CP_TRY(w->bdev->erase(w->bdev->ctx, w->base + w->erased_to, chunk));
        w->erased_to += chunk;
    }
    CP_TRY(w->bdev->write(w->bdev->ctx, w->base + w->pos, w->page, n));
    w->pos += (uint32_t)w->page_len; /* logical length excludes padding */
    w->page_len = 0;
    return CP_OK;
}

static int swr_put(slot_wr_t *w, const uint8_t *p, size_t n)
{
    CP_TRY(cp_sha256_update(&w->sha, p, n));
    while (n) {
        size_t take = CP_MIN(n, PAGE - w->page_len);
        memcpy(w->page + w->page_len, p, take);
        w->page_len += take;
        p += take;
        n -= take;
        if (w->page_len == PAGE) CP_TRY(swr_flush_page(w, false));
    }
    return CP_OK;
}

static int swr_write(void *ctx, const uint8_t *buf, size_t n)
{
    slot_wr_t *w = (slot_wr_t *)ctx;
    while (n) {
        size_t take = CP_MIN(n, (size_t)PAGE);
        size_t ol = 0;
        CP_TRY(cp_gcm_update(&w->gcm, buf, take, w->ebuf, &ol));
        if (ol) CP_TRY(swr_put(w, w->ebuf, ol));
        buf += take;
        n -= take;
    }
    return CP_OK;
}

static int stop_at(int step)
{
    return (cp_vs_test_stop_after_step == step) ? CP_ERR_ABORTED : CP_OK;
}

int cp_vs_save(cp_vault_store_t *vs, cp_db_t *db, const cp_kdf_params_t *kdf, const uint8_t T[32],
               const cp_kdbx_write_opts_t *opts, cp_binding_t binding)
{
    int target = vs->active < 0 ? 0 : 1 - vs->active;
    uint32_t base = slot_base(vs, target);
    cp_slot_info_t info;
    memset(&info, 0, sizeof(info));
    info.generation = (vs->active < 0 ? 0 : vs->slot[vs->active].generation) + 1;
    info.binding = binding;
    info.kdf = *kdf;
    uint8_t W[32], aad[AAD_LEN];
    int rc = cp_rng_bytes(info.wrap_salt, 32);
    if (!rc) rc = cp_rng_bytes(info.iv, 12);
    if (!rc) rc = wrap_key(&info, T, W);
    if (!rc) rc = kcv_of(W, info.kcv);
    if (rc) goto wipe;

    /* Step 1-2: invalidate target slot (header sector erase). */
    rc = vs->bdev->erase(vs->bdev->ctx, base, vs->bdev->erase_size);
    if (rc) goto wipe;
    vs->slot[target].valid = false;
    vs->slot[target].payload_ok = false;
    rc = stop_at(2);
    if (rc) goto wipe;

    /* Step 3: stream model -> KDBX -> GCM -> flash */
    slot_wr_t w;
    memset(&w, 0, sizeof(w));
    w.bdev = vs->bdev;
    w.base = base + CP_VS_HDR_SIZE;
    w.limit = vs->slot_size - CP_VS_HDR_SIZE;
    w.page = (uint8_t *)cp_plat_alloc_large(PAGE + 16);
    w.ebuf = (uint8_t *)cp_plat_alloc_large(PAGE + 16);
    if (!w.page || !w.ebuf) rc = CP_ERR_NOMEM;
    make_aad(&info, aad);
    if (!rc) rc = cp_gcm_start(&w.gcm, true, W, info.iv, aad, sizeof(aad));
    if (!rc) w.gcm_init = true;
    if (!rc) rc = cp_sha256_start(&w.sha);
    if (!rc) {
        cp_writer_t wr = {swr_write, &w};
        rc = cp_kdbx_write(&wr, db, kdf, T, opts);
    }
    if (!rc) {
        size_t fl = 0;
        rc = cp_gcm_finish(&w.gcm, w.ebuf, &fl, info.tag);
        if (!rc && fl) rc = swr_put(&w, w.ebuf, fl);
    }
    if (!rc) rc = swr_flush_page(&w, true);
    if (!rc) rc = cp_sha256_finish(&w.sha, info.payload_sha);
    else cp_sha256_free(&w.sha);
    info.payload_len = w.pos;
    if (w.gcm_init) cp_gcm_free(&w.gcm);
    cp_large_free_wipe(w.page, PAGE + 16);
    cp_large_free_wipe(w.ebuf, PAGE + 16);
    if (rc) goto wipe;
    rc = stop_at(3);
    if (rc) goto wipe;

    /* Step 4: read back and compare SHA-256 of the ciphertext. */
    vs->slot[target] = info;
    vs->slot[target].valid = false; /* not committed yet */
    {
        bool ok = false;
        rc = payload_sha_ok(vs, target, &ok);
        if (!rc && !ok) rc = CP_ERR_INTEGRITY;
        if (rc) goto wipe;
    }
    rc = stop_at(4);
    if (rc) goto wipe;

    /* Step 5: full cryptographic verification of what is on flash. */
    rc = open_with_info(vs, target, &info, T, NULL);
    if (rc) goto wipe;
    rc = stop_at(5);
    if (rc) goto wipe;

    /* Step 6: commit = write header. */
    {
        uint8_t h[HDR_WRITE], back[HDR_WRITE];
        hdr_serialise(&info, h);
        rc = vs->bdev->write(vs->bdev->ctx, base, h, sizeof(h));
        if (rc) goto wipe;
        rc = stop_at(6);
        if (rc) goto wipe;
        /* Step 7: read back header. */
        rc = vs->bdev->read(vs->bdev->ctx, base, back, sizeof(back));
        if (!rc && (memcmp(h, back, HDR_LEN) || !hdr_parse(back, &vs->slot[target], vs->slot_size))) rc = CP_ERR_IO;
        if (rc) goto wipe;
    }
    vs->slot[target].payload_ok = true;
    vs->active = target;
    vs->recovered = false;
    db->dirty = false;
wipe:
    cp_memzero(W, sizeof(W));
    if (rc && rc != CP_ERR_ABORTED) {
        /* Leave the target slot invalid; the previous slot is untouched. */
        vs->slot[target].valid = false;
        vs->slot[target].payload_ok = false;
    }
    return rc;
}

/* ----------------------------------------------------------------- export */

int cp_vs_export(cp_vault_store_t *vs, const uint8_t T[32], cp_writer_t *out)
{
    if (vs->active < 0) return CP_ERR_STATE;
    /* Pass 1: verify everything (tag + KDBX MACs) before emitting a single byte. */
    CP_TRY(cp_vs_open(vs, vs->active, T, NULL));
    /* Pass 2: stream the decrypted (still KDBX-encrypted) file. */
    slot_rd_t r;
    int rc = srd_start(&r, vs, vs->active, &vs->slot[vs->active], T);
    uint8_t *buf = (uint8_t *)cp_plat_alloc_large(PAGE);
    if (!buf) rc = CP_ERR_NOMEM;
    while (!rc) {
        size_t got = 0;
        rc = srd_read(&r, buf, PAGE, &got);
        if (rc || !got) break;
        rc = out->write(out->ctx, buf, got);
    }
    if (!rc && !r.finished) rc = CP_ERR_FORMAT;
    cp_large_free_wipe(buf, PAGE);
    srd_free(&r);
    return rc;
}

/* ---------------------------------------------------------------- restore */

int cp_vs_restore_previous(cp_vault_store_t *vs)
{
    int prev = cp_vs_previous_slot(vs);
    if (prev < 0) return CP_ERR_NOT_FOUND;
    cp_slot_info_t info = vs->slot[prev];
    info.generation = vs->slot[vs->active].generation + 1;
    uint8_t h[HDR_WRITE];
    hdr_serialise(&info, h);
    uint32_t base = slot_base(vs, prev);
    /* Rewriting the header requires erasing its sector; the payload starts at
     * CP_VS_HDR_SIZE and is untouched as long as erase_size <= CP_VS_HDR_SIZE.
     * A power cut between erase and write only loses this *older* version. */
    if (vs->bdev->erase_size > CP_VS_HDR_SIZE) return CP_ERR_UNSUPPORTED;
    CP_TRY(vs->bdev->erase(vs->bdev->ctx, base, vs->bdev->erase_size));
    vs->slot[prev].valid = false;
    CP_TRY(vs->bdev->write(vs->bdev->ctx, base, h, sizeof(h)));
    uint8_t back[HDR_WRITE];
    CP_TRY(vs->bdev->read(vs->bdev->ctx, base, back, sizeof(back)));
    if (!hdr_parse(back, &vs->slot[prev], vs->slot_size)) return CP_ERR_IO;
    vs->slot[prev].payload_ok = true;
    vs->active = prev;
    return CP_OK;
}

int cp_vs_erase_all(cp_vault_store_t *vs)
{
    for (int i = 0; i < 2; i++) {
        /* Erase headers first (instant invalidation), then payload areas. */
        CP_TRY(vs->bdev->erase(vs->bdev->ctx, slot_base(vs, i), vs->bdev->erase_size));
        memset(&vs->slot[i], 0, sizeof(vs->slot[i]));
    }
    vs->active = -1;
    for (int i = 0; i < 2; i++)
        CP_TRY(vs->bdev->erase(vs->bdev->ctx, slot_base(vs, i) + vs->bdev->erase_size,
                               vs->slot_size - vs->bdev->erase_size));
    return CP_OK;
}
