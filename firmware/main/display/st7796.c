/*
 * ST7796S 480x320 IPS over 4-wire SPI (landscape).
 * The frame buffer lives in PSRAM; flushing copies rows through an internal
 * DMA-capable bounce buffer while swapping to big-endian RGB565.
 * SPDX-License-Identifier: Apache-2.0
 */
#include <string.h>

#include "board_pins.h"
#include "cp/platform.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "firmware.h"
#include "freertos/task.h"
#include "sdkconfig.h"

static const char *TAG = "st7796";
#define BOUNCE_ROWS 16
static spi_device_handle_t s_spi;
static uint16_t *s_fb;
static uint16_t *s_bounce;
static bool s_on;

static void cmd(uint8_t c, const uint8_t *data, size_t n)
{
    spi_transaction_t t = {.length = 8, .tx_buffer = &c};
    gpio_set_level(PIN_LCD_DC, 0);
    spi_device_polling_transmit(s_spi, &t);
    if (n) {
        spi_transaction_t d = {.length = n * 8, .tx_buffer = data};
        gpio_set_level(PIN_LCD_DC, 1);
        spi_device_polling_transmit(s_spi, &d);
    }
}

static void init_panel(void)
{
    gpio_set_level(PIN_LCD_RST_N, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(PIN_LCD_RST_N, 1);
    vTaskDelay(pdMS_TO_TICKS(120));
    cmd(0x01, NULL, 0); /* SWRESET */
    vTaskDelay(pdMS_TO_TICKS(120));
    cmd(0x11, NULL, 0); /* SLPOUT */
    vTaskDelay(pdMS_TO_TICKS(120));
    cmd(0xF0, (const uint8_t[]){0xC3}, 1); /* command set control: enable part 1 */
    cmd(0xF0, (const uint8_t[]){0x96}, 1); /* enable part 2 */
    cmd(0x36, (const uint8_t[]){0x28}, 1); /* MADCTL: MV (landscape) + BGR — adjust per panel mounting */
    cmd(0x3A, (const uint8_t[]){0x55}, 1); /* COLMOD: 16 bpp */
    cmd(0xB4, (const uint8_t[]){0x01}, 1); /* 1-dot inversion */
    cmd(0x21, NULL, 0);                    /* INVON (IPS panels) */
    cmd(0xF0, (const uint8_t[]){0x3C}, 1);
    cmd(0xF0, (const uint8_t[]){0x69}, 1);
    cmd(0x13, NULL, 0); /* NORON */
    cmd(0x29, NULL, 0); /* DISPON */
    vTaskDelay(pdMS_TO_TICKS(20));
}

void st7796_backlight(uint8_t pct)
{
    if (pct > 100) pct = 100;
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, (uint32_t)pct * 1023u / 100u);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

void st7796_power(bool on)
{
    if (on == s_on) return;
    if (on) {
        gpio_set_level(PIN_LCD_PWR_EN, 1);
        vTaskDelay(pdMS_TO_TICKS(5));
        init_panel();
    } else {
        st7796_backlight(0);
        cmd(0x28, NULL, 0); /* DISPOFF */
        cmd(0x10, NULL, 0); /* SLPIN */
        gpio_set_level(PIN_LCD_PWR_EN, 0);
    }
    s_on = on;
}

esp_err_t st7796_init(void)
{
    s_fb = heap_caps_calloc(CP_LCD_W * CP_LCD_H, sizeof(uint16_t), MALLOC_CAP_SPIRAM);
    s_bounce = heap_caps_malloc(CP_LCD_W * BOUNCE_ROWS * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!s_fb || !s_bounce) {
        ESP_LOGE(TAG, "no memory for frame buffer");
        return ESP_ERR_NO_MEM;
    }
    spi_bus_config_t bus = {.mosi_io_num = PIN_LCD_MOSI, .miso_io_num = -1, .sclk_io_num = PIN_LCD_SCLK,
                            .quadwp_io_num = -1, .quadhd_io_num = -1,
                            .max_transfer_sz = CP_LCD_W * BOUNCE_ROWS * 2 + 16};
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO));
    spi_device_interface_config_t dev = {.clock_speed_hz = CONFIG_CP_LCD_SPI_MHZ * 1000 * 1000, .mode = 0,
                                         .spics_io_num = PIN_LCD_CS, .queue_size = 2};
    ESP_ERROR_CHECK(spi_bus_add_device(SPI2_HOST, &dev, &s_spi));
    ledc_timer_config_t tm = {.speed_mode = LEDC_LOW_SPEED_MODE, .timer_num = LEDC_TIMER_0,
                              .duty_resolution = LEDC_TIMER_10_BIT, .freq_hz = 20000, .clk_cfg = LEDC_AUTO_CLK};
    ledc_timer_config(&tm);
    ledc_channel_config_t ch = {.gpio_num = PIN_LCD_BL_PWM, .speed_mode = LEDC_LOW_SPEED_MODE,
                                .channel = LEDC_CHANNEL_0, .timer_sel = LEDC_TIMER_0, .duty = 0};
    ledc_channel_config(&ch);
    st7796_power(true);
    return ESP_OK;
}

uint16_t *st7796_framebuffer(void)
{
    return s_fb;
}

void st7796_flush(const uint16_t *fb, int x, int y, int w, int h)
{
    if (!s_on || w <= 0 || h <= 0) return;
    uint8_t ca[4] = {(uint8_t)(x >> 8), (uint8_t)x, (uint8_t)((x + w - 1) >> 8), (uint8_t)(x + w - 1)};
    uint8_t ra[4] = {(uint8_t)(y >> 8), (uint8_t)y, (uint8_t)((y + h - 1) >> 8), (uint8_t)(y + h - 1)};
    cmd(0x2A, ca, 4);
    cmd(0x2B, ra, 4);
    cmd(0x2C, NULL, 0);
    gpio_set_level(PIN_LCD_DC, 1);
    for (int row = 0; row < h; row += BOUNCE_ROWS) {
        int rows = h - row < BOUNCE_ROWS ? h - row : BOUNCE_ROWS;
        for (int r = 0; r < rows; r++) {
            const uint16_t *src = fb + (size_t)(y + row + r) * CP_LCD_W + x;
            uint16_t *dst = s_bounce + (size_t)r * w;
            for (int i = 0; i < w; i++) dst[i] = (uint16_t)((src[i] >> 8) | (src[i] << 8));
        }
        spi_transaction_t t = {.length = (size_t)rows * w * 16, .tx_buffer = s_bounce};
        spi_device_polling_transmit(s_spi, &t);
    }
    /* the bounce buffer may contain secret pixels: wipe it */
    memset(s_bounce, 0, CP_LCD_W * BOUNCE_ROWS * 2);
}
