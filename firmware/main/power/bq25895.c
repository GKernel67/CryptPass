/*
 * TI BQ25895 switch-mode charger with NVDC power path (docs/POWER_DESIGN.md).
 * SPDX-License-Identifier: Apache-2.0
 */
#include <math.h>

#include "board_pins.h"
#include "esp_log.h"
#include "firmware.h"
#include "freertos/task.h"

static const char *TAG = "bq25895";
static i2c_master_dev_handle_t s_dev;

/* NTC divider on the TS pin (schematic): REGN - RT1 - TS - (RT2 || NTC) - GND */
#define RT1 5230.0f
#define RT2 30100.0f
#define NTC_R0 10000.0f
#define NTC_B 3435.0f

bool bq25895_present(void)
{
    return s_dev != NULL;
}

static uint8_t rd(uint8_t reg)
{
    uint8_t v = 0;
    i2c_reg_read(s_dev, reg, &v, 1);
    return v;
}

esp_err_t bq25895_init(void)
{
    if (board_i2c_add(I2C_ADDR_BQ25895, &s_dev) != ESP_OK) {
        ESP_LOGW(TAG, "charger not found (bench prototype?)");
        s_dev = NULL;
        return ESP_ERR_NOT_FOUND;
    }
    uint8_t pn = (rd(0x14) >> 3) & 0x07;
    if (pn != 0x07) ESP_LOGW(TAG, "unexpected part number %u", pn);
    i2c_reg_write8(s_dev, 0x00, 0x48); /* EN_ILIM, IINLIM 500 mA until USB-C current is known */
    i2c_reg_write8(s_dev, 0x02, 0x10); /* one-shot ADC, ICO on, no D+/D- detection (lines belong to MCU) */
    i2c_reg_write8(s_dev, 0x03, 0x5A); /* WD_RST, CHG_CONFIG=1, SYS_MIN=3.5 V */
    i2c_reg_write8(s_dev, 0x04, 0x1C); /* ICHG = 1792 mA */
    i2c_reg_write8(s_dev, 0x05, 0x11); /* IPRECHG 128 mA, ITERM 128 mA */
    i2c_reg_write8(s_dev, 0x06, 0x5E); /* VREG 4.208 V, BATLOWV 3.0 V, VRECHG 100 mV */
    i2c_reg_write8(s_dev, 0x07, 0x9D); /* EN_TERM, WATCHDOG 40 s, EN_TIMER 12 h, JEITA_ISET 20 % */
    return ESP_OK;
}

void bq25895_kick_watchdog(void)
{
    if (!s_dev) return;
    i2c_reg_write8(s_dev, 0x03, (uint8_t)(rd(0x03) | 0x40));
}

void bq25895_set_input_limit(uint16_t ma)
{
    if (!s_dev) return;
    if (ma < 100) ma = 100;
    if (ma > 2000) ma = 2000; /* policy cap (connector + thermal budget) */
    i2c_reg_write8(s_dev, 0x00, (uint8_t)(0x40 | ((ma - 100) / 50)));
}

void bq25895_charge_enable(bool en)
{
    if (!s_dev) return;
    uint8_t r = rd(0x03);
    r = en ? (uint8_t)(r | 0x10) : (uint8_t)(r & ~0x10);
    i2c_reg_write8(s_dev, 0x03, r);
}

void bq25895_ship_mode(void)
{
    if (!s_dev) return;
    uint8_t r = rd(0x09);
    i2c_reg_write8(s_dev, 0x09, (uint8_t)((r | 0x20) & ~0x08)); /* BATFET_DIS, no delay */
}

static int16_t ts_to_c10(uint8_t reg10)
{
    float pct = 21.0f + 0.465f * (float)(reg10 & 0x7F);
    float r = pct / 100.0f;
    if (r <= 0.01f || r >= 0.99f) return INT16_MIN;
    float rp = r * RT1 / (1.0f - r);
    if (rp >= RT2) return INT16_MIN;
    float ntc = rp * RT2 / (RT2 - rp);
    float t = 1.0f / (1.0f / 298.15f + logf(ntc / NTC_R0) / NTC_B) - 273.15f;
    return (int16_t)(t * 10.0f);
}

esp_err_t bq25895_status(bool *vbus, cp_chg_state_t *chg, uint16_t *vbat_mv, int16_t *ts_c10)
{
    if (!s_dev) return ESP_ERR_INVALID_STATE;
    uint8_t r2 = rd(0x02);
    i2c_reg_write8(s_dev, 0x02, (uint8_t)(r2 | 0x80)); /* CONV_START one-shot */
    for (int i = 0; i < 20 && (rd(0x02) & 0x80); i++) vTaskDelay(pdMS_TO_TICKS(10));
    uint8_t st = rd(0x0B), fault = rd(0x0C);
    *vbus = (st >> 2) & 1; /* PG_STAT */
    switch ((st >> 3) & 3) {
    case 1: *chg = CP_CHG_PRECHARGE; break;
    case 2: *chg = CP_CHG_FAST; break;
    case 3: *chg = CP_CHG_DONE; break;
    default: *chg = CP_CHG_NONE; break;
    }
    if (fault & 0x38) *chg = CP_CHG_FAULT; /* CHRG_FAULT / BAT_FAULT */
    *vbat_mv = (uint16_t)(2304 + 20 * (rd(0x0E) & 0x7F));
    *ts_c10 = ts_to_c10(rd(0x10));
    return ESP_OK;
}
