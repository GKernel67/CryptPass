/*
 * TI TCA8418 keypad scan controller (6x10 matrix, hardware debounce, FIFO).
 * SPDX-License-Identifier: Apache-2.0
 */
#include "board_pins.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "firmware.h"
#include "freertos/task.h"

#define REG_CFG 0x01
#define REG_INT_STAT 0x02
#define REG_KEY_LCK_EC 0x03
#define REG_KEY_EVENT_A 0x04
#define REG_KP_GPIO1 0x1D
#define REG_KP_GPIO2 0x1E
#define REG_KP_GPIO3 0x1F

static const char *TAG = "tca8418";
static i2c_master_dev_handle_t s_dev;

esp_err_t tca8418_init(void)
{
    gpio_set_level(PIN_KEY_RST_N, 0);
    vTaskDelay(pdMS_TO_TICKS(2));
    gpio_set_level(PIN_KEY_RST_N, 1);
    vTaskDelay(pdMS_TO_TICKS(2));
    esp_err_t e = board_i2c_add(I2C_ADDR_TCA8418, &s_dev);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "not found (%s)", esp_err_to_name(e));
        return e;
    }
    i2c_reg_write8(s_dev, REG_KP_GPIO1, 0x3F); /* ROW0..5 in keypad matrix */
    i2c_reg_write8(s_dev, REG_KP_GPIO2, 0xFF); /* COL0..7 */
    i2c_reg_write8(s_dev, REG_KP_GPIO3, 0x03); /* COL8..9 */
    i2c_reg_write8(s_dev, REG_CFG, 0x11);      /* KE_IEN | INT_CFG (re-assert while events pending) */
    i2c_reg_write8(s_dev, REG_INT_STAT, 0x1F); /* clear */
    return ESP_OK;
}

int tca8418_read_events(uint8_t *events, int max)
{
    if (!s_dev) return 0;
    uint8_t cnt = 0;
    if (i2c_reg_read(s_dev, REG_KEY_LCK_EC, &cnt, 1) != ESP_OK) return 0;
    int n = cnt & 0x0F;
    int got = 0;
    for (int i = 0; i < n && got < max; i++) {
        uint8_t ev;
        if (i2c_reg_read(s_dev, REG_KEY_EVENT_A, &ev, 1) != ESP_OK || ev == 0) break;
        events[got++] = ev;
    }
    i2c_reg_write8(s_dev, REG_INT_STAT, 0x01);
    return got;
}
