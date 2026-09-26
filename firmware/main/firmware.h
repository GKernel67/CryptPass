/*
 * Firmware-internal interfaces between the ESP32-S3 platform modules.
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include "cp/ui.h"
#include "driver/i2c_master.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"

/* UI event queue (single consumer: UI task) */
extern QueueHandle_t g_ui_queue;
bool fw_post_event(const cp_event_t *ev, TickType_t wait);

/* board */
esp_err_t board_i2c_init(void);
i2c_master_bus_handle_t board_i2c_bus(void);
esp_err_t board_i2c_add(uint8_t addr, i2c_master_dev_handle_t *out);
esp_err_t i2c_reg_read(i2c_master_dev_handle_t d, uint8_t reg, uint8_t *buf, size_t n);
esp_err_t i2c_reg_write8(i2c_master_dev_handle_t d, uint8_t reg, uint8_t val);
esp_err_t i2c_reg_write16be(i2c_master_dev_handle_t d, uint8_t reg, uint16_t val);
void board_gpio_early_init(void);
void board_led(bool on);
void board_beep(uint16_t hz, uint16_t ms);

/* display */
esp_err_t st7796_init(void);
void st7796_power(bool on);
void st7796_flush(const uint16_t *fb, int x, int y, int w, int h);
void st7796_backlight(uint8_t pct);
uint16_t *st7796_framebuffer(void);

/* input */
esp_err_t tca8418_init(void);
int tca8418_read_events(uint8_t *events, int max); /* returns count; bit7 = press */
void input_task_start(void);

/* battery / power / thermal */
esp_err_t max17048_init(void);
esp_err_t max17048_read(uint16_t *mv, uint8_t *soc, int16_t *rate_pct_h);
void max17048_hibernate(bool on);
esp_err_t bq25895_init(void);
bool bq25895_present(void);
esp_err_t bq25895_status(bool *vbus, cp_chg_state_t *chg, uint16_t *vbat_mv, int16_t *ts_temp_c10);
void bq25895_set_input_limit(uint16_t ma);
void bq25895_charge_enable(bool en);
void bq25895_kick_watchdog(void);
void bq25895_ship_mode(void);
uint16_t usbc_detect_current_ma(void);
esp_err_t thermal_init(void);
int16_t thermal_die_c10(void);
void power_task_start(void);
void power_get(cp_power_info_t *out);

/* storage */
cp_bdev_t *flash_bdev_get(const char *label);
esp_err_t kv_init(void);

/* security */
void security_harvest_entropy_early(void);
esp_err_t security_device_key_init(void);
void security_fill_info(cp_secinfo_t *out);

/* USB */
void usb_link_start(void);
void usb_link_set_enabled(bool en);
int usb_link_write(const uint8_t *buf, size_t n);
void usb_link_frame_done(void);

/* worker */
void worker_start(void);
