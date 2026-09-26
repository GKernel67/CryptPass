/*
 * Host implementation of cp/platform.h (simulator + tests).
 * All hardware here is MOCKED. Nothing in this file is used on the device.
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "cp/crypto.h"
#include "miniz.h"
#include "sim.h"

/* ------------------------------------------------------------------ time */

static bool s_virtual;
static uint64_t s_vtime_ms;
static struct timespec s_t0;

uint32_t cp_plat_millis(void)
{
    if (s_virtual) return (uint32_t)s_vtime_ms;
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)((t.tv_sec - s_t0.tv_sec) * 1000 + (t.tv_nsec - s_t0.tv_nsec) / 1000000);
}

static int64_t s_time_offset;
int64_t cp_plat_unix_time(void)
{
    return (int64_t)time(NULL) + s_time_offset;
}

void cp_plat_set_unix_time(int64_t t)
{
    s_time_offset = t - (int64_t)time(NULL);
}

void sim_use_virtual_time(bool on)
{
    s_virtual = on;
}

void sim_advance_ms(uint32_t ms)
{
    s_vtime_ms += ms;
}

/* ---------------------------------------------------------------- memory */

void *cp_plat_alloc_internal(size_t n)
{
    return malloc(n);
}
void cp_plat_free_internal(void *p)
{
    free(p);
}
void *cp_plat_alloc_large(size_t n)
{
    return malloc(n);
}
void cp_plat_free_large(void *p)
{
    free(p);
}

/* ----------------------------------------------------- entropy / eFuse */

int cp_plat_entropy(uint8_t *buf, size_t n)
{
    size_t o = 0;
    while (o < n) {
        ssize_t r = getrandom(buf + o, n - o, 0);
        if (r < 0) {
            if (errno == EINTR) continue;
            return CP_ERR_CRYPTO;
        }
        o += (size_t)r;
    }
    return CP_OK;
}

static bool s_devkey_on;
static uint8_t s_devkey[32];
static bool s_devkey_loaded;
static char s_dir[512];

static void load_devkey(void)
{
    if (s_devkey_loaded) return;
    s_devkey_loaded = true;
    if (s_dir[0]) {
        char p[600];
        snprintf(p, sizeof(p), "%s/efuse_hmac_key.bin", s_dir);
        FILE *f = fopen(p, "rb");
        if (f) {
            size_t r = fread(s_devkey, 1, 32, f);
            fclose(f);
            if (r == 32) return;
        }
        cp_plat_entropy(s_devkey, 32);
        f = fopen(p, "wb");
        if (f) {
            fwrite(s_devkey, 1, 32, f);
            fclose(f);
        }
        return;
    }
    cp_plat_entropy(s_devkey, 32);
}

void sim_set_device_key(bool provisioned)
{
    s_devkey_on = provisioned;
    load_devkey();
}

int cp_plat_device_hmac(const uint8_t *msg, size_t len, uint8_t out[32])
{
    if (!s_devkey_on) return CP_ERR_NOT_PROVISIONED;
    return cp_hmac_sha256(s_devkey, 32, msg, len, out);
}

int cp_plat_provision_device_key(void)
{
    sim_set_device_key(true);
    return CP_OK;
}

/* ------------------------------------------------------------------- KV */

#define KV_MAX 32
typedef struct {
    char key[16];
    uint16_t len;
    uint8_t val[256];
    bool used;
} kv_t;
static kv_t s_kv[KV_MAX];

static void kv_persist(void)
{
    if (!s_dir[0]) return;
    char p[600], tmp[610];
    snprintf(p, sizeof(p), "%s/nvs.bin", s_dir);
    snprintf(tmp, sizeof(tmp), "%s.tmp", p);
    FILE *f = fopen(tmp, "wb");
    if (!f) return;
    fwrite(s_kv, sizeof(s_kv), 1, f);
    fflush(f);
    fsync(fileno(f));
    fclose(f);
    rename(tmp, p); /* atomic replace, like NVS journaling */
}

static void kv_load(void)
{
    memset(s_kv, 0, sizeof(s_kv));
    if (!s_dir[0]) return;
    char p[600];
    snprintf(p, sizeof(p), "%s/nvs.bin", s_dir);
    FILE *f = fopen(p, "rb");
    if (!f) return;
    if (fread(s_kv, sizeof(s_kv), 1, f) != 1) memset(s_kv, 0, sizeof(s_kv));
    fclose(f);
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
    if (strlen(key) >= 16 || len > 256) return CP_ERR_ARG;
    kv_t *e = kv_find(key);
    for (int i = 0; !e && i < KV_MAX; i++)
        if (!s_kv[i].used) e = &s_kv[i];
    if (!e) return CP_ERR_LIMIT;
    e->used = true;
    strcpy(e->key, key);
    memcpy(e->val, buf, len);
    e->len = (uint16_t)len;
    kv_persist();
    return CP_OK;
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
    if (e) memset(e, 0, sizeof(*e));
    kv_persist();
    return CP_OK;
}

/* ---------------------------------------------------------------- flash */

typedef struct {
    uint8_t *mem;
    uint32_t size;
    int fd;
} flash_t;
static flash_t s_vault, s_staging;
static long s_fail_bytes = -1, s_fail_erases = -1;
static bool s_failed;

static int fl_read(void *ctx, uint32_t off, void *buf, size_t n)
{
    flash_t *f = (flash_t *)ctx;
    if (s_failed) return CP_ERR_IO;
    if ((uint64_t)off + n > f->size) return CP_ERR_ARG;
    memcpy(buf, f->mem + off, n);
    return CP_OK;
}

static int fl_write(void *ctx, uint32_t off, const void *buf, size_t n)
{
    flash_t *f = (flash_t *)ctx;
    if (s_failed) return CP_ERR_IO;
    if ((uint64_t)off + n > f->size) return CP_ERR_ARG;
    if ((off % 16) || (n % 16)) return CP_ERR_ARG; /* flash-encryption alignment rule */
    const uint8_t *s = (const uint8_t *)buf;
    size_t todo = n;
    if (s_fail_bytes >= 0 && (long)n > s_fail_bytes) {
        todo = (size_t)s_fail_bytes; /* partial program, then "power loss" */
        s_failed = true;
    }
    for (size_t i = 0; i < todo; i++) f->mem[off + i] &= s[i]; /* NOR: 1 -> 0 only */
    if (s_fail_bytes >= 0) s_fail_bytes -= (long)todo;
    return s_failed ? CP_ERR_IO : CP_OK;
}

static int fl_erase(void *ctx, uint32_t off, size_t n)
{
    flash_t *f = (flash_t *)ctx;
    if (s_failed) return CP_ERR_IO;
    if ((off % 4096) || (n % 4096) || (uint64_t)off + n > f->size) return CP_ERR_ARG;
    if (s_fail_erases == 0) {
        /* power lost in the middle of the erase: first half erased */
        memset(f->mem + off, 0xFF, n / 2);
        s_failed = true;
        return CP_ERR_IO;
    }
    if (s_fail_erases > 0) s_fail_erases--;
    memset(f->mem + off, 0xFF, n);
    return CP_OK;
}

static cp_bdev_t s_vault_bdev = {fl_read, fl_write, fl_erase, SIM_VAULT_SIZE, 4096, &s_vault};
static cp_bdev_t s_staging_bdev = {fl_read, fl_write, fl_erase, SIM_STAGING_SIZE, 4096, &s_staging};

static void flash_open(flash_t *f, uint32_t size, const char *name)
{
    f->size = size;
    f->fd = -1;
    if (s_dir[0]) {
        char p[600];
        snprintf(p, sizeof(p), "%s/%s", s_dir, name);
        bool fresh = access(p, F_OK) != 0;
        f->fd = open(p, O_RDWR | O_CREAT, 0600);
        if (f->fd >= 0 && ftruncate(f->fd, size) == 0) {
            f->mem = (uint8_t *)mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, f->fd, 0);
            if (f->mem == MAP_FAILED) f->mem = NULL;
            if (f->mem && fresh) memset(f->mem, 0xFF, size);
            if (f->mem) return;
        }
    }
    f->mem = (uint8_t *)malloc(size);
    memset(f->mem, 0xFF, size);
}

static void flash_close(flash_t *f)
{
    if (!f->mem) return;
    if (f->fd >= 0) {
        msync(f->mem, f->size, MS_SYNC);
        munmap(f->mem, f->size);
        close(f->fd);
    } else {
        free(f->mem);
    }
    memset(f, 0, sizeof(*f));
}

cp_bdev_t *cp_plat_vault_bdev(void)
{
    return &s_vault_bdev;
}
cp_bdev_t *cp_plat_staging_bdev(void)
{
    return &s_staging_bdev;
}

void sim_flash_fail_after(long bytes, long erases)
{
    s_fail_bytes = bytes;
    s_fail_erases = erases;
}
bool sim_flash_failed(void)
{
    return s_failed;
}
void sim_flash_clear_fault(void)
{
    s_failed = false;
    s_fail_bytes = -1;
    s_fail_erases = -1;
}
void sim_flash_corrupt(uint32_t off, uint8_t mask)
{
    if (off < s_vault.size) s_vault.mem[off] ^= mask;
}
uint8_t *sim_flash_raw(void)
{
    return s_vault.mem;
}

/* ------------------------------------------------------- retained memory */

static uint8_t s_rtc[256];
void *cp_plat_retained_mem(size_t *len)
{
    *len = sizeof(s_rtc);
    return s_rtc;
}

void sim_power_cycle(void)
{
    memset(s_rtc, 0, sizeof(s_rtc));
    s_failed = false;
    s_fail_bytes = -1;
    s_fail_erases = -1;
}

/* --------------------------------------------------------------- display */

static uint16_t s_fb[CP_LCD_W * CP_LCD_H];
static uint32_t s_flushes;
static uint8_t s_backlight;
static bool s_display_on;
static bool s_led;

uint16_t *cp_plat_framebuffer(void)
{
    return s_fb;
}
void cp_plat_display_flush(int x, int y, int w, int h)
{
    (void)x;
    (void)y;
    (void)w;
    (void)h;
    s_flushes++;
}
void cp_plat_display_power(bool on)
{
    s_display_on = on;
}
void cp_plat_backlight(uint8_t p)
{
    s_backlight = p;
}
uint32_t sim_flush_count(void)
{
    return s_flushes;
}
bool sim_display_on(void)
{
    return s_display_on;
}
uint8_t sim_backlight(void)
{
    return s_backlight;
}

int sim_save_png(const char *path)
{
    uint8_t *rgb = (uint8_t *)malloc(CP_LCD_W * CP_LCD_H * 3);
    if (!rgb) return -1;
    for (int i = 0; i < CP_LCD_W * CP_LCD_H; i++) {
        uint16_t c = s_fb[i];
        uint8_t r = (uint8_t)((c >> 11) & 0x1F), g = (uint8_t)((c >> 5) & 0x3F), b = (uint8_t)(c & 0x1F);
        rgb[i * 3] = (uint8_t)((r << 3) | (r >> 2));
        rgb[i * 3 + 1] = (uint8_t)((g << 2) | (g >> 4));
        rgb[i * 3 + 2] = (uint8_t)((b << 3) | (b >> 2));
    }
    size_t len = 0;
    void *png = tdefl_write_image_to_png_file_in_memory_ex(rgb, CP_LCD_W, CP_LCD_H, 3, &len, 6, MZ_FALSE);
    free(rgb);
    if (!png) return -1;
    FILE *f = fopen(path, "wb");
    int rc = -1;
    if (f) {
        rc = fwrite(png, 1, len, f) == len ? 0 : -1;
        fclose(f);
    }
    mz_free(png);
    return rc;
}

/* ------------------------------------------------------------ indicators */

void cp_plat_beep(uint16_t f, uint16_t ms)
{
    (void)f;
    (void)ms;
}
void cp_plat_status_led(bool on)
{
    s_led = on;
}
bool sim_status_led(void)
{
    return s_led;
}

/* ----------------------------------------------------------------- power */

static cp_power_info_t s_power = {
    .valid = true, .soc_pct = 76, .vbat_mv = 3950, .rate_pct_per_h = -2, .usb_present = false,
    .input_limit_ma = 0, .chg = CP_CHG_NONE, .batt_temp_c10 = 265, .die_temp_c10 = 348,
};
static bool s_charge_en = true, s_shipped, s_slept;

void cp_plat_power_info(cp_power_info_t *out)
{
    *out = s_power;
}
cp_power_info_t *sim_power(void)
{
    return &s_power;
}
void cp_plat_charge_enable(bool en)
{
    s_charge_en = en;
}
void cp_plat_ship_mode(void)
{
    s_shipped = true;
}
void cp_plat_deep_sleep(void)
{
    s_slept = true;
}
void cp_plat_reboot(void)
{
}
bool sim_shipped(void)
{
    return s_shipped;
}
bool sim_slept(void)
{
    return s_slept;
}
void sim_clear_power_flags(void)
{
    s_shipped = s_slept = false;
}

/* -------------------------------------------------------------- security */

void cp_plat_security_info(cp_secinfo_t *o)
{
    memset(o, 0, sizeof(*o));
    o->is_simulator = true;
    o->device_key_provisioned = s_devkey_on;
    strcpy(o->chip, "Host simulator");
}

void cp_plat_yield(void)
{
}

/* ------------------------------------------------------------------ jobs */

static sim_job_hook_t s_job_hook;
void sim_set_job_hook(sim_job_hook_t hook)
{
    s_job_hook = hook;
}

int cp_plat_submit_job(cp_job_fn fn, void *arg, uint32_t job_id)
{
    int rc = fn(arg);
    if (s_job_hook) s_job_hook(job_id, rc);
    return CP_OK;
}

/* ------------------------------------------------------------------- USB */

static uint8_t s_usb_out[1u << 20];
static size_t s_usb_len;
static bool s_usb_on;

void cp_plat_usb_mode(bool en)
{
    s_usb_on = en;
}
bool sim_usb_enabled(void)
{
    return s_usb_on;
}
int cp_plat_usb_write(const uint8_t *buf, size_t n)
{
    if (s_usb_len + n > sizeof(s_usb_out)) return CP_ERR_LIMIT;
    memcpy(s_usb_out + s_usb_len, buf, n);
    s_usb_len += n;
    return CP_OK;
}
size_t sim_usb_take(uint8_t *buf, size_t cap)
{
    size_t n = CP_MIN(cap, s_usb_len);
    memcpy(buf, s_usb_out, n);
    memmove(s_usb_out, s_usb_out + n, s_usb_len - n);
    s_usb_len -= n;
    return n;
}

/* ------------------------------------------------------------------- OTA */

static size_t s_ota_size, s_ota_expected;
static bool s_ota_active, s_ota_activated;

int cp_plat_ota_begin(uint32_t size)
{
    s_ota_size = 0;
    s_ota_expected = size;
    s_ota_active = true;
    s_ota_activated = false;
    return CP_OK;
}
int cp_plat_ota_write(const uint8_t *buf, size_t n)
{
    (void)buf;
    if (!s_ota_active) return CP_ERR_STATE;
    s_ota_size += n;
    return s_ota_size <= s_ota_expected ? CP_OK : CP_ERR_LIMIT;
}
int cp_plat_ota_end(void)
{
    if (!s_ota_active) return CP_ERR_STATE;
    s_ota_active = false;
    return s_ota_size == s_ota_expected ? CP_OK : CP_ERR_FORMAT; /* MOCKED: no signature check */
}
int cp_plat_ota_activate(void)
{
    s_ota_activated = true;
    return CP_OK;
}
void cp_plat_ota_abort(void)
{
    s_ota_active = false;
}
size_t sim_ota_size(void)
{
    return s_ota_size;
}
bool sim_ota_activated(void)
{
    return s_ota_activated;
}

const char *cp_plat_build_info(void)
{
    return "Host simulator (MOCKED hardware)";
}

/* ------------------------------------------------------------------ init */

void sim_init(const char *state_dir)
{
    clock_gettime(CLOCK_MONOTONIC, &s_t0);
    s_dir[0] = 0;
    if (state_dir) {
        mkdir(state_dir, 0700);
        snprintf(s_dir, sizeof(s_dir), "%s", state_dir);
    }
    s_devkey_loaded = false;
    kv_load();
    flash_open(&s_vault, SIM_VAULT_SIZE, "flash_vault.bin");
    flash_open(&s_staging, SIM_STAGING_SIZE, "flash_staging.bin");
    sim_flash_clear_fault();
}

void sim_shutdown(void)
{
    flash_close(&s_vault);
    flash_close(&s_staging);
}
