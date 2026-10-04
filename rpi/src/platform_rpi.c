/*
 * cp/platform.h for bare-metal Raspberry Pi (BCM2836/BCM2837, 32-bit).
 * Status of every function: docs/RASPBERRY_PI.md §3.
 * SPDX-License-Identifier: Apache-2.0
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cp/platform.h"
#include "rpi.h"

#ifndef RPI_STATUS_LED_GPIO
#define RPI_STATUS_LED_GPIO -1 /* e.g. 26 for an LED (+ resistor) on header pin 37 */
#endif

/* ------------------------------------------------------------------ time */

static int64_t s_epoch_at_boot; /* 0 = wall clock unknown (no RTC on the Pi) */

uint32_t cp_plat_millis(void)
{
    return (uint32_t)(timer_us() / 1000u);
}

int64_t cp_plat_unix_time(void)
{
    if (!s_epoch_at_boot) return 0;
    return s_epoch_at_boot + (int64_t)(timer_us() / 1000000u);
}

void cp_plat_set_unix_time(int64_t t)
{
    s_epoch_at_boot = t - (int64_t)(timer_us() / 1000000u);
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

/* -------------------------------------------------------- entropy / keys */

int cp_plat_entropy(uint8_t *buf, size_t n)
{
    while (n) {
        uint32_t w;
        if (!hwrng_read(&w)) return CP_ERR_CRYPTO;
        size_t k = n < 4 ? n : 4;
        memcpy(buf, &w, k);
        buf += k;
        n -= k;
    }
    return CP_OK;
}

/* The BCM283x has no write-only key storage (its OTP is readable by any
 * code running on the ARM), so vaults are never device-bound on the Pi. */
int cp_plat_device_hmac(const uint8_t *msg, size_t len, uint8_t out[32])
{
    (void)msg;
    (void)len;
    (void)out;
    return CP_ERR_NOT_PROVISIONED;
}

int cp_plat_provision_device_key(void)
{
    return CP_ERR_UNSUPPORTED;
}

static uint8_t s_retained[256];
void *cp_plat_retained_mem(size_t *len)
{
    *len = sizeof(s_retained);
    return s_retained;
}

/* --------------------------------------------------------------- display */

static uint16_t s_fb[CP_LCD_W * CP_LCD_H] __attribute__((aligned(64)));
static uint8_t s_level = 100; /* pixel intensity in percent */
static bool s_display_on = true;

/* HDMI/DSI monitors have their own brightness control and no software backlight:
 * settings of 50 % and above show the picture unchanged; below that (and the
 * UI's idle dimming at 20 %) the pixels are darkened. */
static uint8_t level_of(uint8_t percent)
{
    return percent >= 50 ? 100 : (uint8_t)(percent * 2u);
}

uint16_t *cp_plat_framebuffer(void)
{
    return s_fb;
}

void cp_plat_display_flush(int x, int y, int w, int h)
{
    if (s_display_on) fb_flush(s_fb, x, y, w, h, s_level);
}

void cp_plat_display_power(bool on)
{
    if (on == s_display_on) return;
    s_display_on = on;
    fb_blank(!on);
}

void cp_plat_backlight(uint8_t percent)
{
    if (percent > 100) percent = 100;
    uint8_t level = level_of(percent);
    if (level == s_level) return;
    s_level = level;
    if (s_display_on && level) fb_flush(s_fb, 0, 0, CP_LCD_W, CP_LCD_H, level); /* re-tone the whole picture */
}

/* ------------------------------------------------------------ indicators */

void cp_plat_beep(uint16_t freq_hz, uint16_t ms)
{
    (void)freq_hz; /* no buzzer on the Pi build */
    (void)ms;
}

void cp_plat_status_led(bool on)
{
#if RPI_STATUS_LED_GPIO >= 0
    static bool init;
    if (!init) {
        gpio_fsel(RPI_STATUS_LED_GPIO, GPIO_OUT);
        init = true;
    }
    gpio_write(RPI_STATUS_LED_GPIO, on);
#else
    (void)on;
#endif
}

/* ----------------------------------------------------------------- power */

static bool s_gauge_present;

void rpi_power_init(void)
{
    s_gauge_present = gauge_init();
    if (s_gauge_present) rpi_log("power: MAX1704x fuel gauge found\n");
}

void cp_plat_power_info(cp_power_info_t *o)
{
    memset(o, 0, sizeof(*o));
    o->batt_temp_c10 = INT16_MIN;
    o->die_temp_c10 = INT16_MIN;
    uint32_t t[2] = {0, 0};
    if (mbox_property(MBOX_TAG_GET_TEMPERATURE, t, 1, 2) >= 8 && t[1] > 0 && t[1] < 150000)
        o->die_temp_c10 = (int16_t)(t[1] / 100u); /* millidegree C -> 0.1 C */
    if (s_gauge_present && gauge_read(&o->vbat_mv, &o->soc_pct, &o->rate_pct_per_h)) {
        o->valid = true;
        o->usb_present = o->rate_pct_per_h > 0;
        o->chg = o->usb_present ? (o->soc_pct >= 100 ? CP_CHG_DONE : CP_CHG_FAST) : CP_CHG_NONE;
    }
    /* Without a gauge the Pi is mains/USB powered: valid=false hides the battery
     * icon and disables the battery policy (die temperature is still reported). */
}

void cp_plat_charge_enable(bool en)
{
    (void)en; /* charging is handled by the power supply / UPS HAT */
}

static void watchdog_reset(uint32_t partition)
{
    const uint32_t PM_RSTC = 0x10001Cu, PM_RSTS = 0x100020u, PM_WDOG = 0x100024u, PASS = 0x5A000000u;
    uint32_t rsts = mmio_r(PM_RSTS) & 0x00FFFAAAu; /* keep all but the partition bits */
    /* partition number is spread over the even bits 0..10 (firmware convention; 63 = halt) */
    rsts |= (partition & 1u) | ((partition & 2u) << 1) | ((partition & 4u) << 2) | ((partition & 8u) << 3) |
            ((partition & 16u) << 4) | ((partition & 32u) << 5);
    mmio_w(PM_RSTS, PASS | rsts);
    mmio_w(PM_WDOG, PASS | 10u);
    mmio_w(PM_RSTC, PASS | (mmio_r(PM_RSTC) & ~0x30u) | 0x20u);
    for (;;) __asm__ volatile("wfe");
}

void cp_plat_ship_mode(void)
{
    /* "Power off": wipe the frame buffer, then ask the firmware to halt
     * (watchdog reset into partition 63). Unplug to finish. */
    rpi_log("power: halt (safe to unplug)\n");
    memset(s_fb, 0, sizeof(s_fb));
    fb_blank(true);
    delay_ms(20);
    watchdog_reset(63);
}

void cp_plat_deep_sleep(void)
{
    /* No deep sleep on the Pi: the display stays blank (vault already wiped)
     * and the next key press wakes the UI. */
}

void cp_plat_reboot(void)
{
    rpi_log("power: reboot\n");
    delay_ms(20);
    watchdog_reset(0);
}

/* -------------------------------------------------------------- security */

void cp_plat_security_info(cp_secinfo_t *o)
{
    memset(o, 0, sizeof(*o));
    uint32_t rev[1] = {0};
    mbox_property(MBOX_TAG_GET_BOARD_REV, rev, 0, 1);
    uint32_t type = (rev[0] >> 4) & 0xFFu, proc = (rev[0] >> 12) & 0xFu;
    const char *soc = proc == 1 ? "BCM2836" : proc == 2 ? "BCM2837" : proc == 0 ? "BCM2835" : "BCM27xx";
    const char *model = type == 0x04 ? "Pi 2B" : type == 0x08 ? "Pi 3B" : type == 0x0D ? "Pi 3B+"
                        : type == 0x12 ? "Pi Zero 2W" : type == 0x0A ? "CM3" : "Pi";
    snprintf(o->chip, sizeof(o->chip), "%s %s", soc, model);
}

/* ------------------------------------------------------------------- OTA */
/* Updates are installed by replacing kernel7.img on the SD card's boot
 * partition. The GPU boot ROM has no signature check on the Pi 2/3, so an
 * on-device update path could not be verified and is not offered. */

int cp_plat_ota_begin(uint32_t image_size)
{
    (void)image_size;
    return CP_ERR_UNSUPPORTED;
}
int cp_plat_ota_write(const uint8_t *buf, size_t n)
{
    (void)buf;
    (void)n;
    return CP_ERR_STATE;
}
int cp_plat_ota_end(void)
{
    return CP_ERR_STATE;
}
int cp_plat_ota_activate(void)
{
    return CP_ERR_UNSUPPORTED;
}
void cp_plat_ota_abort(void)
{
}

const char *cp_plat_build_info(void)
{
    return "Raspberry Pi bare-metal, " __DATE__;
}
