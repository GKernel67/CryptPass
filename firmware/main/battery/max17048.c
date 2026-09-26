/*
 * MAX17048 ModelGauge fuel gauge.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "board_pins.h"
#include "esp_log.h"
#include "firmware.h"

#define REG_VCELL 0x02
#define REG_SOC 0x04
#define REG_HIBRT 0x0A
#define REG_CONFIG 0x0C
#define REG_CRATE 0x16

static i2c_master_dev_handle_t s_dev;

static esp_err_t rd16(uint8_t reg, uint16_t *v)
{
    uint8_t b[2];
    esp_err_t e = i2c_reg_read(s_dev, reg, b, 2);
    if (e == ESP_OK) *v = (uint16_t)((b[0] << 8) | b[1]);
    return e;
}

static esp_err_t wr16(uint8_t reg, uint16_t v)
{
    /* MAX17048 registers are 16-bit big-endian and must be written as a pair */
    return i2c_reg_write16be(s_dev, reg, v);
}

esp_err_t max17048_init(void)
{
    esp_err_t e = board_i2c_add(I2C_ADDR_MAX17048, &s_dev);
    if (e != ESP_OK) {
        ESP_LOGW("max17048", "fuel gauge not found");
        s_dev = NULL;
        return e;
    }
    /* CONFIG: RCOMP default 0x97, ALRT at 5 % (ATHD = 32 - 5 = 27) */
    return wr16(REG_CONFIG, (uint16_t)(0x9700 | (32 - 5)));
}

esp_err_t max17048_read(uint16_t *mv, uint8_t *soc, int16_t *rate)
{
    if (!s_dev) return ESP_ERR_INVALID_STATE;
    uint16_t v, s, r;
    esp_err_t e = rd16(REG_VCELL, &v);
    if (e == ESP_OK) e = rd16(REG_SOC, &s);
    if (e == ESP_OK) e = rd16(REG_CRATE, &r);
    if (e != ESP_OK) return e;
    *mv = (uint16_t)(((uint32_t)v * 78125u) / 1000000u); /* 78.125 uV/LSB */
    unsigned pct = s >> 8;
    *soc = (uint8_t)(pct > 100 ? 100 : pct);
    *rate = (int16_t)(((int32_t)(int16_t)r * 208) / 1000); /* 0.208 %/h per LSB */
    return ESP_OK;
}

void max17048_hibernate(bool on)
{
    if (s_dev) wr16(REG_HIBRT, on ? 0xFFFF : 0x0000);
}
