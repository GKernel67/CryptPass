/*
 * Platform abstraction: everything the portable core needs from the outside.
 * Implemented by firmware/main (ESP32-S3) and tools/simulator (host).
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include "cp/cp.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Time ---- */
uint32_t cp_plat_millis(void);            /* monotonic since boot */
int64_t cp_plat_unix_time(void);          /* wall clock (seconds); 0 if unknown */
void cp_plat_set_unix_time(int64_t t);

/* ---- Memory ---- */
void *cp_plat_alloc_internal(size_t n);   /* internal SRAM (secrets, keys) */
void cp_plat_free_internal(void *p);
void *cp_plat_alloc_large(size_t n);      /* PSRAM on target (vault arena, KDF memory) */
void cp_plat_free_large(void *p);

/* ---- Entropy / device key ---- */
/* Fill buf with hardware entropy. Returns CP_OK or error. */
int cp_plat_entropy(uint8_t *buf, size_t n);
/* HMAC-SHA256 with the device-bound eFuse key (never readable by software).
 * Returns CP_ERR_NOT_PROVISIONED if no key is provisioned. */
int cp_plat_device_hmac(const uint8_t *msg, size_t len, uint8_t out[32]);

/* ---- Persistent key/value settings (NVS on target) ---- */
int cp_kv_get_u32(const char *key, uint32_t *val);     /* CP_ERR_NOT_FOUND if absent */
int cp_kv_set_u32(const char *key, uint32_t val);      /* must be durable when it returns */
int cp_kv_get_blob(const char *key, void *buf, size_t *len);
int cp_kv_set_blob(const char *key, const void *buf, size_t len);
int cp_kv_erase(const char *key);

/* ---- Block devices (raw flash partitions) ---- */
typedef struct cp_bdev {
    int (*read)(void *ctx, uint32_t off, void *buf, size_t n);
    int (*write)(void *ctx, uint32_t off, const void *buf, size_t n);
    int (*erase)(void *ctx, uint32_t off, size_t n); /* off/n multiples of erase_size */
    uint32_t size;
    uint32_t erase_size;
    void *ctx;
} cp_bdev_t;

cp_bdev_t *cp_plat_vault_bdev(void);      /* 2 slots */
cp_bdev_t *cp_plat_staging_bdev(void);    /* import staging area */

/* Memory that survives deep sleep but not power loss (RTC slow memory). */
void *cp_plat_retained_mem(size_t *len);

/* ---- Display ---- */
#define CP_LCD_W 480
#define CP_LCD_H 320
uint16_t *cp_plat_framebuffer(void);     /* CP_LCD_W * CP_LCD_H RGB565 */
void cp_plat_display_flush(int x, int y, int w, int h);
void cp_plat_display_power(bool on);
void cp_plat_backlight(uint8_t percent);

/* ---- Indicators ---- */
void cp_plat_beep(uint16_t freq_hz, uint16_t ms);
void cp_plat_status_led(bool on);

/* ---- Power ---- */
typedef enum { CP_CHG_NONE = 0, CP_CHG_PRECHARGE, CP_CHG_FAST, CP_CHG_DONE, CP_CHG_FAULT } cp_chg_state_t;
typedef struct {
    bool valid;
    uint8_t soc_pct;          /* 0..100 */
    uint16_t vbat_mv;
    int16_t rate_pct_per_h;   /* +charging / -discharging (x10 not used) */
    bool usb_present;
    uint16_t input_limit_ma;
    cp_chg_state_t chg;
    int16_t batt_temp_c10;    /* battery temperature in 0.1 C, INT16_MIN if unknown */
    int16_t die_temp_c10;
} cp_power_info_t;
void cp_plat_power_info(cp_power_info_t *out);
void cp_plat_charge_enable(bool en);
void cp_plat_ship_mode(void);             /* power off; does not return on target */
void cp_plat_deep_sleep(void);            /* sleep until key/button; does not return on target */
void cp_plat_reboot(void);

/* ---- Security status (read from eFuses on target) ---- */
typedef struct {
    bool secure_boot;
    bool flash_encryption;
    bool flash_enc_release;
    bool jtag_disabled;
    bool download_mode_secure;   /* secure download mode or disabled */
    bool device_key_provisioned; /* HMAC eFuse key present */
    bool nvs_encrypted;
    bool is_simulator;
    uint16_t secure_version;     /* anti-rollback counter */
    char chip[24];
} cp_secinfo_t;
void cp_plat_security_info(cp_secinfo_t *out);
/* Burn the HMAC device key (irreversible). Only offered in production mode. */
int cp_plat_provision_device_key(void);

/* Give other tasks a chance to run during long computations (worker only). */
void cp_plat_yield(void);

/* ---- Worker jobs ---- */
typedef int (*cp_job_fn)(void *arg);
/* Run fn(arg) on the worker. Completion is reported with an EV_JOB_DONE event
 * carrying job_id and the return code. The host simulator runs synchronously. */
int cp_plat_submit_job(cp_job_fn fn, void *arg, uint32_t job_id);

/* ---- USB transfer channel (CDC) ---- */
void cp_plat_usb_mode(bool enabled);              /* start/stop processing CDC input */
int cp_plat_usb_write(const uint8_t *buf, size_t n);

/* ---- Firmware update sink ---- */
int cp_plat_ota_begin(uint32_t image_size);
int cp_plat_ota_write(const uint8_t *buf, size_t n);
int cp_plat_ota_end(void);                        /* verifies image (signature in production) */
int cp_plat_ota_activate(void);                   /* set boot partition (reboot separately) */
void cp_plat_ota_abort(void);

/* ---- Firmware info ---- */
const char *cp_plat_build_info(void);             /* e.g. "ESP-IDF v5.5.5, 2026-09-26" */

#ifdef __cplusplus
}
#endif
