# CryptPass — GPIO Map (ESP32-S3-WROOM-1-N16R8)

Source of truth for firmware: `firmware/main/board/board_pins.h` — keep both in sync.

## 1. Pins that must not be used

| GPIO | Reason |
|---|---|
| 26–32 | Connected to in-package/in-module SPI flash and PSRAM (not exposed on WROOM-1) |
| **35, 36, 37** | Used by **octal PSRAM** on N16R8 (exposed on the module but unusable) |
| 19, 20 | USB D−/D+ (reserved for USB) |
| 0 | Strapping: boot mode (must be high for SPI boot) — only BOOT test pad with 10 kΩ pull-up |
| 3 | Strapping: JTAG signal source — left unconnected (internal floating default selects USB-JTAG) |
| 45 | Strapping: VDD_SPI voltage — must be **low** at reset (3.3 V flash); left NC (internal pull-down) |
| 46 | Strapping: ROM messages / boot mode — left NC (internal pull-down) |

## 2. Allocation

| GPIO | Signal | Dir | Peripheral | Pull / notes |
|---|---|---|---|---|
| 0 | BOOT (test pad) | in | strap | 10 kΩ pull-up; not used by firmware |
| 1 | PWR_BTN_N | in | GPIO, **RTC wake (EXT1)** | 100 kΩ ext pull-up, 10 nF RC; low = pressed; also diode-OR to BQ25895 QON |
| 2 | KEY_INT_N | in | GPIO, **RTC wake (EXT1)** | TCA8418 INT open-drain, 10 kΩ ext pull-up |
| 3 | — | — | strap | NC |
| 4 | USB_CC1_SENSE | analog | ADC1_CH3 | via 10 kΩ; 0–2.1 V |
| 5 | USB_CC2_SENSE | analog | ADC1_CH4 | via 10 kΩ |
| 6 | CHG_INT_N | in | GPIO, RTC wake (EXT1) | BQ25895 INT (open-drain, 256 µs pulse), 10 kΩ pull-up |
| 7 | FG_ALRT_N | in | GPIO | MAX17048 ALRT open-drain, 10 kΩ pull-up |
| 8 | TP_GPIO8 | — | — | spare, test pad |
| 9 | LCD_DC | out | GPIO | data/command |
| 10 | LCD_CS_N | out | SPI2 (FSPI) CS0 **IO-MUX** | |
| 11 | LCD_MOSI | out | SPI2 D **IO-MUX** | 80 MHz capable via IO-MUX |
| 12 | LCD_SCLK | out | SPI2 CLK **IO-MUX** | 33 Ω series at source |
| 13 | LCD_PWR_EN | out | GPIO | TPS22917 EN; 100 kΩ pull-down (display off at reset) |
| 14 | LCD_RST_N | out | GPIO | 10 kΩ pull-up |
| 15 | (XTAL_32K_P) | — | — | footprint for optional 32.768 kHz crystal (better RTC accuracy in sleep); otherwise spare |
| 16 | (XTAL_32K_N) | — | — | as above |
| 17 | I2C_SDA | io | I2C0 | 2.2 kΩ pull-up to 3V3 |
| 18 | I2C_SCL | out | I2C0 | 2.2 kΩ pull-up to 3V3; 400 kHz |
| 19 | USB_DN | io | USB PHY | USBLC6-2 ESD |
| 20 | USB_DP | io | USB PHY | USBLC6-2 ESD |
| 21 | LCD_BL_PWM | out | LEDC ch0, 20 kHz | 100 kΩ pull-down → backlight off at reset |
| 38 | KEY_RST_N | out | GPIO | TCA8418 RESET, 10 kΩ pull-up |
| 39 | MTCK | — | JTAG | test pad only; disabled by eFuse in production |
| 40 | MTDO | — | JTAG | test pad only |
| 41 | MTDI | — | JTAG | test pad only |
| 42 | MTMS | — | JTAG | test pad only |
| 43 | U0TXD | out | UART0 | test pad only; console disabled in production |
| 44 | U0RXD | in | UART0 | test pad only |
| 47 | BUZZER_PWM | out | LEDC ch1, 2.7 kHz | 100 kΩ pull-down; AO3400A gate |
| 48 | STATUS_LED | out | GPIO | green LED + 1 kΩ to GND; "vault unlocked" indicator |

EN (CHIP_PU): 10 kΩ pull-up + 1 µF to GND (RC delay per Espressif guidelines), test pad.

## 3. Checks performed

| Check | Result |
|---|---|
| Strapping pins (0, 3, 45, 46) | Not driven by any peripheral at reset. GPIO0 pull-up; 3/45/46 NC. ✔ |
| Flash/PSRAM pins (26–32, 35–37) | Unused. ✔ |
| USB pins (19/20) | Only USB. ✔ |
| JTAG (39–42) | Only test pads; no functional signal depends on them. ✔ |
| ADC | CC sensing on **ADC1** (ADC2 is shared with Wi-Fi; ADC1 avoids conflicts). Entropy-source note: `bootloader_random_enable()` uses the SAR ADC — firmware harvests boot entropy **before** initialising the ADC driver, then disables it (see SECURITY.md §4). ✔ |
| Input-only pins | ESP32-S3 has no input-only pins (unlike classic ESP32). ✔ |
| RTC wake capable | Deep-sleep EXT1 wake requires RTC GPIOs 0–21: PWR_BTN_N=1, KEY_INT_N=2, CHG_INT_N=6. ✔ |
| GPIO47/48 voltage | 3.3 V domain on N16R8 (3.3 V octal PSRAM). If N16R16**V** (1.8 V PSRAM) is used, GPIO47/48 become 1.8 V — buzzer/LED drive must then move (e.g. to GPIO8/15). ⚠ documented |
| SPI clock via IO-MUX | GPIO10/11/12 are FSPI IO-MUX pins → 80 MHz without GPIO-matrix delay. ✔ |
| Default states at reset | Backlight off, display unpowered, buzzer off (pull-downs). ✔ |
| Free pins | 8, 15, 16 (+ ROW6/ROW7 on TCA8418 as GPIO expanders) |

## 4. P0 bench prototype pin mapping (ESP32-S3-DevKitC-1-N16R8)

The DevKitC exposes the same GPIO numbers; identical firmware pin map is
used. Differences: DevKitC's GPIO48 drives an addressable RGB LED (status
LED will show as the WS2812 data line — harmless, the LED just won't light
as intended), GPIO0 has the BOOT button, and the second USB connector is a
USB-UART bridge on GPIO43/44.
