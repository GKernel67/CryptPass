/*
 * Board bring-up: I2C bus, GPIO defaults, status LED, buzzer.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "board_pins.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_log.h"
#include "firmware.h"
#include "freertos/task.h"

static const char *TAG = "board";
static i2c_master_bus_handle_t s_bus;
static SemaphoreHandle_t s_i2c_lock;

void board_gpio_early_init(void)
{
    /* Safe defaults first: display unpowered, backlight/buzzer off, LED off. */
    gpio_config_t out = {
        .pin_bit_mask = (1ULL << PIN_LCD_PWR_EN) | (1ULL << PIN_LCD_RST_N) | (1ULL << PIN_STATUS_LED) |
                        (1ULL << PIN_KEY_RST_N) | (1ULL << PIN_LCD_DC),
        .mode = GPIO_MODE_OUTPUT,
    };
    gpio_config(&out);
    gpio_set_level(PIN_LCD_PWR_EN, 0);
    gpio_set_level(PIN_STATUS_LED, 0);
    gpio_set_level(PIN_KEY_RST_N, 1);
    gpio_set_level(PIN_LCD_RST_N, 1);
    gpio_config_t in = {
        .pin_bit_mask = (1ULL << PIN_PWR_BTN_N) | (1ULL << PIN_KEY_INT_N) | (1ULL << PIN_CHG_INT_N) |
                        (1ULL << PIN_FG_ALRT_N),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE, /* external pull-ups exist; internal ones help on the bench */
    };
    gpio_config(&in);

    ledc_timer_config_t bz = {.speed_mode = LEDC_LOW_SPEED_MODE, .timer_num = LEDC_TIMER_1,
                              .duty_resolution = LEDC_TIMER_10_BIT, .freq_hz = 2700, .clk_cfg = LEDC_AUTO_CLK};
    ledc_timer_config(&bz);
    ledc_channel_config_t ch = {.gpio_num = PIN_BUZZER, .speed_mode = LEDC_LOW_SPEED_MODE, .channel = LEDC_CHANNEL_1,
                                .timer_sel = LEDC_TIMER_1, .duty = 0};
    ledc_channel_config(&ch);
}

esp_err_t board_i2c_init(void)
{
    s_i2c_lock = xSemaphoreCreateMutex();
    i2c_master_bus_config_t cfg = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = PIN_I2C_SDA,
        .scl_io_num = PIN_I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    esp_err_t err = i2c_new_master_bus(&cfg, &s_bus);
    if (err != ESP_OK) ESP_LOGE(TAG, "i2c bus init failed: %s", esp_err_to_name(err));
    return err;
}

i2c_master_bus_handle_t board_i2c_bus(void)
{
    return s_bus;
}

esp_err_t board_i2c_add(uint8_t addr, i2c_master_dev_handle_t *out)
{
    esp_err_t err = i2c_master_probe(s_bus, addr, 50);
    if (err != ESP_OK) return err;
    i2c_device_config_t d = {.dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = addr, .scl_speed_hz = I2C_FREQ_HZ};
    return i2c_master_bus_add_device(s_bus, &d, out);
}

esp_err_t i2c_reg_read(i2c_master_dev_handle_t d, uint8_t reg, uint8_t *buf, size_t n)
{
    xSemaphoreTake(s_i2c_lock, portMAX_DELAY);
    esp_err_t e = i2c_master_transmit_receive(d, &reg, 1, buf, n, 50);
    xSemaphoreGive(s_i2c_lock);
    return e;
}

esp_err_t i2c_reg_write8(i2c_master_dev_handle_t d, uint8_t reg, uint8_t val)
{
    uint8_t b[2] = {reg, val};
    xSemaphoreTake(s_i2c_lock, portMAX_DELAY);
    esp_err_t e = i2c_master_transmit(d, b, 2, 50);
    xSemaphoreGive(s_i2c_lock);
    return e;
}

esp_err_t i2c_reg_write16be(i2c_master_dev_handle_t d, uint8_t reg, uint16_t val)
{
    uint8_t b[3] = {reg, (uint8_t)(val >> 8), (uint8_t)val};
    xSemaphoreTake(s_i2c_lock, portMAX_DELAY);
    esp_err_t e = i2c_master_transmit(d, b, 3, 50);
    xSemaphoreGive(s_i2c_lock);
    return e;
}

void board_led(bool on)
{
    gpio_set_level(PIN_STATUS_LED, on ? 1 : 0);
}

void board_beep(uint16_t hz, uint16_t ms)
{
    if (!hz || !ms) return;
    ledc_set_freq(LEDC_LOW_SPEED_MODE, LEDC_TIMER_1, hz);
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1, 512);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1);
    vTaskDelay(pdMS_TO_TICKS(ms));
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1, 0);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1);
}
