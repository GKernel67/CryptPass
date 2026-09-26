/*
 * ESP32-S3 implementation of the remaining cp/platform.h functions.
 * SPDX-License-Identifier: Apache-2.0
 */
#include <string.h>
#include <sys/time.h>

#include "board_pins.h"
#include "cp/platform.h"
#include "cp/secmem.h"
#include "driver/gpio.h"
#include "driver/rtc_io.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_sleep.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "firmware.h"
#include "freertos/task.h"

/* ---- time ---- */
uint32_t cp_plat_millis(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

int64_t cp_plat_unix_time(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return tv.tv_sec > 1600000000 ? tv.tv_sec : 0; /* RTC keeps time through deep sleep */
}

void cp_plat_set_unix_time(int64_t t)
{
    struct timeval tv = {.tv_sec = (time_t)t};
    settimeofday(&tv, NULL);
}

/* ---- memory ---- */
void *cp_plat_alloc_internal(size_t n)
{
    return heap_caps_malloc(n, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}
void cp_plat_free_internal(void *p)
{
    heap_caps_free(p);
}
void *cp_plat_alloc_large(size_t n)
{
    void *p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : heap_caps_malloc(n, MALLOC_CAP_8BIT);
}
void cp_plat_free_large(void *p)
{
    heap_caps_free(p);
}

/* ---- block devices / retained memory ---- */
cp_bdev_t *cp_plat_vault_bdev(void)
{
    return flash_bdev_get("vault");
}
cp_bdev_t *cp_plat_staging_bdev(void)
{
    return flash_bdev_get("staging");
}

static RTC_NOINIT_ATTR uint8_t s_retained[256];
void *cp_plat_retained_mem(size_t *len)
{
    *len = sizeof(s_retained);
    return s_retained;
}

/* ---- display / indicators ---- */
uint16_t *cp_plat_framebuffer(void)
{
    return st7796_framebuffer();
}
void cp_plat_display_flush(int x, int y, int w, int h)
{
    st7796_flush(st7796_framebuffer(), x, y, w, h);
}
void cp_plat_display_power(bool on)
{
    st7796_power(on);
}
void cp_plat_backlight(uint8_t p)
{
    st7796_backlight(p);
}
void cp_plat_beep(uint16_t hz, uint16_t ms)
{
    board_beep(hz, ms);
}
void cp_plat_status_led(bool on)
{
    board_led(on);
}

/* ---- power ---- */
void cp_plat_power_info(cp_power_info_t *out)
{
    power_get(out);
}
void cp_plat_charge_enable(bool en)
{
    bq25895_charge_enable(en);
}

static void sleep_now(bool ship)
{
    st7796_backlight(0);
    st7796_power(false);
    board_led(false);
    if (ship && bq25895_present()) {
        bq25895_ship_mode(); /* BATFET off: the device loses power unless USB is present */
        vTaskDelay(pdMS_TO_TICKS(500));
    }
    /* Deep sleep until a key, the power button or the charger wakes us. */
    uint64_t mask = (1ULL << PIN_PWR_BTN_N) | (ship ? 0 : (1ULL << PIN_KEY_INT_N) | (1ULL << PIN_CHG_INT_N));
    esp_sleep_enable_ext1_wakeup_io(mask, ESP_EXT1_WAKEUP_ANY_LOW);
    esp_deep_sleep_start();
}

void cp_plat_ship_mode(void)
{
    sleep_now(true);
}
void cp_plat_deep_sleep(void)
{
    sleep_now(false);
}
void cp_plat_reboot(void)
{
    vTaskDelay(pdMS_TO_TICKS(200));
    esp_restart();
}

void cp_plat_yield(void)
{
    vTaskDelay(1);
}

/* ---- security ---- */
void cp_plat_security_info(cp_secinfo_t *o)
{
    security_fill_info(o);
}

/* ---- USB ---- */
void cp_plat_usb_mode(bool en)
{
    usb_link_set_enabled(en);
}
int cp_plat_usb_write(const uint8_t *buf, size_t n)
{
    return usb_link_write(buf, n);
}

const char *cp_plat_build_info(void)
{
    static char s[64];
    if (!s[0]) {
        const esp_app_desc_t *d = esp_app_get_description();
        snprintf(s, sizeof(s), "IDF %s, %s", d->idf_ver, d->date);
    }
    return s;
}
