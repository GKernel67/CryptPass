/*
 * Persistent storage on the SD card: a raw MBR partition of type 0xDA
 * ("non-FS data") next to the FAT boot partition.
 *
 *   offset    size     content
 *   0         512 B    superblock "CPRPIDAT" (layout version)
 *   64 KiB    64 KiB   settings/KV copy A   \ written alternately, sequence
 *   128 KiB   64 KiB   settings/KV copy B   / number + CRC-32: atomic update
 *   1 MiB     16 MiB   vault (two A/B slots, cp_vault_store)
 *   17 MiB    16 MiB   import staging
 *
 * The block devices emulate the NOR-flash contract the core was written for
 * (16-byte write alignment, 4 KiB erase to 0xFF), so vault_store.c runs
 * unchanged. A completed SD write command (busy released) is durable.
 * SPDX-License-Identifier: Apache-2.0
 */
#include <stdio.h>
#include <string.h>

#include "cp/crypto.h"
#include "cp/platform.h"
#include "cp/secmem.h"
#include "rpi.h"

#define PART_TYPE 0xDAu
#define SB_MAGIC "CPRPIDAT"
#define LAYOUT_VERSION 1u
#define KV_A_OFF (64u * 1024u)
#define KV_B_OFF (128u * 1024u)
#define KV_AREA (64u * 1024u)
#define VAULT_OFF (1u * 1024u * 1024u)
#define VAULT_SIZE (16u * 1024u * 1024u)
#define STAGING_OFF (VAULT_OFF + VAULT_SIZE)
#define STAGING_SIZE (16u * 1024u * 1024u)
#define MIN_PART_BYTES (STAGING_OFF + STAGING_SIZE)

static uint32_t s_part_lba, s_part_blocks;
static bool s_ok;
static char s_status[64] = "not initialised";
static uint8_t s_sec[512] __attribute__((aligned(8)));

const char *storage_status(void)
{
    return s_status;
}

/* ------------------------------------------------------------ raw access */

static int part_read(uint32_t off, void *buf, size_t n)
{
    uint8_t *d = (uint8_t *)buf;
    while (n) {
        uint32_t lba = s_part_lba + off / 512u, in = off % 512u;
        if (in == 0 && n >= 512u) {
            uint32_t cnt = (uint32_t)(n / 512u);
            if (cnt > 128) cnt = 128;
            if (sd_read(lba, cnt, d)) return CP_ERR_IO;
            d += cnt * 512u;
            off += cnt * 512u;
            n -= cnt * 512u;
            continue;
        }
        if (sd_read(lba, 1, s_sec)) return CP_ERR_IO;
        size_t take = 512u - in;
        if (take > n) take = n;
        memcpy(d, s_sec + in, take);
        d += take;
        off += (uint32_t)take;
        n -= take;
    }
    return CP_OK;
}

static int part_write(uint32_t off, const void *buf, size_t n)
{
    const uint8_t *s = (const uint8_t *)buf;
    while (n) {
        uint32_t lba = s_part_lba + off / 512u, in = off % 512u;
        if (in == 0 && n >= 512u) {
            uint32_t cnt = (uint32_t)(n / 512u);
            if (cnt > 128) cnt = 128;
            if (sd_write(lba, cnt, s)) return CP_ERR_IO;
            s += cnt * 512u;
            off += cnt * 512u;
            n -= cnt * 512u;
            continue;
        }
        if (sd_read(lba, 1, s_sec)) return CP_ERR_IO; /* read-modify-write of a partial sector */
        size_t take = 512u - in;
        if (take > n) take = n;
        memcpy(s_sec + in, s, take);
        if (sd_write(lba, 1, s_sec)) return CP_ERR_IO;
        s += take;
        off += (uint32_t)take;
        n -= take;
    }
    return CP_OK;
}

static int part_fill_ff(uint32_t off, size_t n)
{
    while (n) {
        uint32_t cnt = (uint32_t)(n / 512u);
        if (cnt > 256) cnt = 256;
        if (sd_write(s_part_lba + off / 512u, cnt, NULL)) return CP_ERR_IO;
        off += cnt * 512u;
        n -= cnt * 512u;
    }
    return CP_OK;
}

/* ------------------------------------------------------------- block devs */

typedef struct {
    uint32_t base;
} area_t;
static area_t s_vault_area = {VAULT_OFF}, s_staging_area = {STAGING_OFF};

static int bd_read(void *ctx, uint32_t off, void *buf, size_t n)
{
    const area_t *a = (const area_t *)ctx;
    if (!s_ok) return CP_ERR_IO;
    return part_read(a->base + off, buf, n);
}

static int bd_write(void *ctx, uint32_t off, const void *buf, size_t n)
{
    const area_t *a = (const area_t *)ctx;
    if (!s_ok) return CP_ERR_IO;
    if ((off % 16u) || (n % 16u)) return CP_ERR_ARG; /* same contract as the encrypted flash */
    return part_write(a->base + off, buf, n);
}

static int bd_erase(void *ctx, uint32_t off, size_t n)
{
    const area_t *a = (const area_t *)ctx;
    if (!s_ok) return CP_ERR_IO;
    if ((off % 4096u) || (n % 4096u)) return CP_ERR_ARG;
    return part_fill_ff(a->base + off, n);
}

static cp_bdev_t s_vault_bdev = {bd_read, bd_write, bd_erase, VAULT_SIZE, 4096, &s_vault_area};
static cp_bdev_t s_staging_bdev = {bd_read, bd_write, bd_erase, STAGING_SIZE, 4096, &s_staging_area};

cp_bdev_t *cp_plat_vault_bdev(void)
{
    return &s_vault_bdev;
}

cp_bdev_t *cp_plat_staging_bdev(void)
{
    return &s_staging_bdev;
}

/* -------------------------------------------------------------------- KV */

#define KV_MAX 32
#define KV_KEY 16
#define KV_VAL 256
typedef struct {
    char key[KV_KEY];
    uint16_t len;
    uint8_t val[KV_VAL];
    bool used;
} kv_t;
static kv_t s_kv[KV_MAX];
static uint32_t s_kv_seq;
static uint8_t s_kv_img[KV_MAX * (1 + KV_KEY + 2 + KV_VAL) + 32] __attribute__((aligned(8)));

/* image: "CPKV" | u32 version | u32 seq | u32 body_len | u32 crc32(body) | body
 * body : per entry  u8 keylen | key | u16 len | value */
static size_t kv_serialise(uint32_t seq)
{
    uint8_t *p = s_kv_img + 20;
    for (int i = 0; i < KV_MAX; i++) {
        if (!s_kv[i].used) continue;
        uint8_t kl = (uint8_t)strlen(s_kv[i].key);
        *p++ = kl;
        memcpy(p, s_kv[i].key, kl);
        p += kl;
        cp_wr16(p, s_kv[i].len);
        p += 2;
        memcpy(p, s_kv[i].val, s_kv[i].len);
        p += s_kv[i].len;
    }
    uint32_t body = (uint32_t)(p - (s_kv_img + 20));
    memcpy(s_kv_img, "CPKV", 4);
    cp_wr32(s_kv_img + 4, 1);
    cp_wr32(s_kv_img + 8, seq);
    cp_wr32(s_kv_img + 12, body);
    cp_wr32(s_kv_img + 16, cp_crc32(0, s_kv_img + 20, body));
    size_t total = 20u + body;
    size_t padded = (total + 511u) & ~(size_t)511u;
    memset(s_kv_img + total, 0xFF, padded - total);
    return padded;
}

static bool kv_parse(uint32_t *seq)
{
    if (memcmp(s_kv_img, "CPKV", 4) || cp_rd32(s_kv_img + 4) != 1) return false;
    uint32_t body = cp_rd32(s_kv_img + 12);
    if (body > sizeof(s_kv_img) - 20) return false;
    if (cp_crc32(0, s_kv_img + 20, body) != cp_rd32(s_kv_img + 16)) return false;
    *seq = cp_rd32(s_kv_img + 8);
    return true;
}

static void kv_decode(void)
{
    memset(s_kv, 0, sizeof(s_kv));
    uint32_t body = cp_rd32(s_kv_img + 12);
    const uint8_t *p = s_kv_img + 20, *end = p + body;
    for (int i = 0; i < KV_MAX && p < end; i++) {
        uint8_t kl = *p++;
        if (kl >= KV_KEY || p + kl + 2 > end) break;
        memcpy(s_kv[i].key, p, kl);
        p += kl;
        uint16_t len = cp_rd16(p);
        p += 2;
        if (len > KV_VAL || p + len > end) {
            memset(&s_kv[i], 0, sizeof(s_kv[i]));
            break;
        }
        memcpy(s_kv[i].val, p, len);
        p += len;
        s_kv[i].len = len;
        s_kv[i].used = true;
    }
}

static void kv_load(void)
{
    memset(s_kv, 0, sizeof(s_kv));
    s_kv_seq = 0;
    uint32_t seq_a = 0, seq_b = 0;
    bool a = part_read(KV_A_OFF, s_kv_img, sizeof(s_kv_img)) == CP_OK && kv_parse(&seq_a);
    bool b = part_read(KV_B_OFF, s_kv_img, sizeof(s_kv_img)) == CP_OK && kv_parse(&seq_b);
    if (!a && !b) return;
    bool use_b = b && (!a || (int32_t)(seq_b - seq_a) > 0);
    if (!use_b) part_read(KV_A_OFF, s_kv_img, sizeof(s_kv_img));
    s_kv_seq = use_b ? seq_b : seq_a;
    kv_decode();
    cp_memzero(s_kv_img, sizeof(s_kv_img));
}

static int kv_persist(void)
{
    if (!s_ok) return CP_ERR_IO;
    uint32_t seq = s_kv_seq + 1u;
    size_t n = kv_serialise(seq);
    /* odd sequence numbers go to copy A, even to B: the previous copy survives a torn write */
    int rc = part_write((seq & 1u) ? KV_A_OFF : KV_B_OFF, s_kv_img, n);
    cp_memzero(s_kv_img, sizeof(s_kv_img));
    if (rc == CP_OK) s_kv_seq = seq;
    return rc;
}

static kv_t *kv_find(const char *key)
{
    for (int i = 0; i < KV_MAX; i++)
        if (s_kv[i].used && !strcmp(s_kv[i].key, key)) return &s_kv[i];
    return NULL;
}

int cp_kv_get_blob(const char *key, void *buf, size_t *len)
{
    kv_t *e = kv_find(key);
    if (!e) return CP_ERR_NOT_FOUND;
    if (*len < e->len) return CP_ERR_LIMIT;
    memcpy(buf, e->val, e->len);
    *len = e->len;
    return CP_OK;
}

int cp_kv_set_blob(const char *key, const void *buf, size_t len)
{
    if (strlen(key) >= KV_KEY || len > KV_VAL) return CP_ERR_ARG;
    kv_t *e = kv_find(key);
    kv_t backup;
    bool existed = e != NULL;
    if (e) backup = *e;
    for (int i = 0; !e && i < KV_MAX; i++)
        if (!s_kv[i].used) e = &s_kv[i];
    if (!e) return CP_ERR_LIMIT;
    e->used = true;
    memset(e->key, 0, sizeof(e->key));
    memcpy(e->key, key, strlen(key)); /* < KV_KEY, checked above */
    memcpy(e->val, buf, len);
    e->len = (uint16_t)len;
    int rc = kv_persist();
    if (rc) { /* keep RAM consistent with what is on the card */
        if (existed)
            *e = backup;
        else
            memset(e, 0, sizeof(*e));
    }
    return rc;
}

int cp_kv_get_u32(const char *key, uint32_t *val)
{
    uint8_t b[4];
    size_t l = 4;
    CP_TRY(cp_kv_get_blob(key, b, &l));
    if (l != 4) return CP_ERR_FORMAT;
    *val = cp_rd32(b);
    return CP_OK;
}

int cp_kv_set_u32(const char *key, uint32_t val)
{
    uint8_t b[4];
    cp_wr32(b, val);
    return cp_kv_set_blob(key, b, 4);
}

int cp_kv_erase(const char *key)
{
    kv_t *e = kv_find(key);
    if (!e) return CP_OK;
    kv_t backup = *e;
    memset(e, 0, sizeof(*e));
    int rc = kv_persist();
    if (rc) *e = backup;
    return rc;
}

/* ------------------------------------------------------------------ init */

int storage_init(void)
{
    s_ok = false;
    if (sd_init()) {
        snprintf(s_status, sizeof(s_status), "no SD card");
        return CP_ERR_IO;
    }
    if (sd_read(0, 1, s_sec)) {
        snprintf(s_status, sizeof(s_status), "SD read error");
        return CP_ERR_IO;
    }
    if (s_sec[510] != 0x55 || s_sec[511] != 0xAA) {
        snprintf(s_status, sizeof(s_status), "no MBR on SD card");
        return CP_ERR_FORMAT;
    }
    for (int i = 0; i < 4; i++) {
        const uint8_t *e = s_sec + 446 + i * 16;
        if (e[4] != PART_TYPE) continue;
        s_part_lba = cp_rd32(e + 8);
        s_part_blocks = cp_rd32(e + 12);
        break;
    }
    if (!s_part_lba) {
        snprintf(s_status, sizeof(s_status), "no 0xDA data partition");
        return CP_ERR_NOT_FOUND;
    }
    if ((uint64_t)s_part_blocks * 512u < MIN_PART_BYTES) {
        snprintf(s_status, sizeof(s_status), "data partition < %u MiB", MIN_PART_BYTES >> 20);
        return CP_ERR_LIMIT;
    }
    if (sd_read(s_part_lba, 1, s_sec)) return CP_ERR_IO;
    if (memcmp(s_sec, SB_MAGIC, 8)) {
        /* Fresh partition: write the superblock and mark the vault/staging erased. */
        rpi_log("storage: formatting data partition (%lu MiB)\n", (unsigned long)(s_part_blocks / 2048u));
        s_ok = true;
        if (part_fill_ff(KV_A_OFF, 2u * KV_AREA) || part_fill_ff(VAULT_OFF, 4096u) ||
            part_fill_ff(VAULT_OFF + VAULT_SIZE / 2u, 4096u) || part_fill_ff(STAGING_OFF, 4096u)) {
            s_ok = false;
            snprintf(s_status, sizeof(s_status), "format failed");
            return CP_ERR_IO;
        }
        memset(s_sec, 0, sizeof(s_sec));
        memcpy(s_sec, SB_MAGIC, 8);
        cp_wr32(s_sec + 8, LAYOUT_VERSION);
        cp_wr32(s_sec + 12, cp_crc32(0, s_sec, 12));
        if (sd_write(s_part_lba, 1, s_sec)) {
            s_ok = false;
            return CP_ERR_IO;
        }
    } else if (cp_rd32(s_sec + 8) != LAYOUT_VERSION || cp_rd32(s_sec + 12) != cp_crc32(0, s_sec, 12)) {
        snprintf(s_status, sizeof(s_status), "unknown data layout");
        return CP_ERR_FORMAT;
    }
    s_ok = true;
    kv_load();
    snprintf(s_status, sizeof(s_status), "SD data partition @%lu, %lu MiB", (unsigned long)s_part_lba,
             (unsigned long)(s_part_blocks / 2048u));
    rpi_log("storage: %s\n", s_status);
    return CP_OK;
}
