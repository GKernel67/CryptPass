/*
 * Host simulator platform — extra controls used by tests and the simulator.
 * Everything here is MOCKED hardware; see docs/TEST_PLAN.md.
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include "cp/platform.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SIM_VAULT_SIZE (4u * 1024u * 1024u)
#define SIM_STAGING_SIZE (6u * 1024u * 1024u)

/* state_dir: directory for persistent flash/NVS images, or NULL for RAM only. */
void sim_init(const char *state_dir);
void sim_shutdown(void);

/* Virtual monotonic clock (tests). */
void sim_use_virtual_time(bool on);
void sim_advance_ms(uint32_t ms);

/* Remove power: clears retained (RTC) memory and RAM-only state. */
void sim_power_cycle(void);

/* MOCKED eFuse HMAC key. */
void sim_set_device_key(bool provisioned);

/* Power/battery simulation (MOCKED). */
cp_power_info_t *sim_power(void);

/* Flash fault injection: after `bytes` more bytes are programmed (or `erases`
 * more erase operations), the flash stops working (simulated power cut).
 * Pass -1 to disable. */
void sim_flash_fail_after(long bytes, long erases);
bool sim_flash_failed(void);
void sim_flash_clear_fault(void);
/* Corrupt a byte on the vault flash (bit rot / tampering tests). */
void sim_flash_corrupt(uint32_t off, uint8_t xor_mask);
uint8_t *sim_flash_raw(void);

/* Frame buffer → PNG (uses miniz). Returns 0 on success. */
int sim_save_png(const char *path);
uint32_t sim_flush_count(void);

/* Worker jobs complete synchronously and call this hook (UI glue). */
typedef void (*sim_job_hook_t)(uint32_t job_id, int rc);
void sim_set_job_hook(sim_job_hook_t hook);

/* USB channel capture. */
size_t sim_usb_take(uint8_t *buf, size_t cap);
bool sim_usb_enabled(void);

/* Indicators */
bool sim_status_led(void);
uint8_t sim_backlight(void);
bool sim_display_on(void);
bool sim_shipped(void);     /* ship mode requested */
bool sim_slept(void);       /* deep sleep requested */
void sim_clear_power_flags(void);

/* OTA sink (MOCKED: no signature verification on host). */
size_t sim_ota_size(void);
bool sim_ota_activated(void);

#ifdef __cplusplus
}
#endif
