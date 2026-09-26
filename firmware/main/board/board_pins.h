/*
 * CryptPass Rev A pin map — keep in sync with docs/GPIO_MAP.md.
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#define PIN_PWR_BTN_N   1   /* RTC wake (EXT1), ext pull-up */
#define PIN_KEY_INT_N   2   /* TCA8418 INT, RTC wake */
#define PIN_CC1_SENSE   4   /* ADC1_CH3 */
#define PIN_CC2_SENSE   5   /* ADC1_CH4 */
#define PIN_CHG_INT_N   6   /* BQ25895 INT, RTC wake */
#define PIN_FG_ALRT_N   7   /* MAX17048 ALRT */
#define PIN_LCD_DC      9
#define PIN_LCD_CS      10  /* FSPI CS0 (IO-MUX) */
#define PIN_LCD_MOSI    11  /* FSPI D   (IO-MUX) */
#define PIN_LCD_SCLK    12  /* FSPI CLK (IO-MUX) */
#define PIN_LCD_PWR_EN  13  /* TPS22917 EN */
#define PIN_LCD_RST_N   14
#define PIN_I2C_SDA     17
#define PIN_I2C_SCL     18
#define PIN_LCD_BL_PWM  21  /* LEDC */
#define PIN_KEY_RST_N   38
#define PIN_BUZZER      47  /* LEDC */
#define PIN_STATUS_LED  48

#define I2C_ADDR_TCA8418  0x34
#define I2C_ADDR_MAX17048 0x36
#define I2C_ADDR_BQ25895  0x6A
#define I2C_ADDR_TMP102   0x48
#define I2C_FREQ_HZ       400000
