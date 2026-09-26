# CryptPass Main Board Rev A — Netlist-level schematic

> **Status: NOT YET CAPTURED IN EDA.** This is the connection-level design that
> the KiCad schematic must implement. Values marked † must be recomputed from
> the chosen part's datasheet during capture. Reference designators match
> `hardware/bom/cryptpass_revA_bom.csv`.

## Power

| Net | Connections |
|---|---|
| `VBUS` | J1.A4/A9/B4/B9 (USB-C VBUS) → D1 SMF5.0A (to GND) → C1 1 µF + C2 10 µF (25 V X5R) → U2.VBUS (BQ25895 pin 1, 24) |
| `PMID` | U2.PMID → C3 10 µF |
| `SW` | U2.SW → L1 2.2 µH → `VSYS` |
| `BTST` | U2.BTST → C4 47 nF → `SW` |
| `REGN` | U2.REGN → C5 4.7 µF → GND; R_TS1 5.23 kΩ† → `TS` |
| `TS` | U2.TS ← R_TS1; R_TS2 30.1 kΩ† → GND; J2.3 (battery NTC 10 kΩ B3435 to GND inside pack) |
| `VSYS` | U2.SYS → C6/C7 2×22 µF; U5.VIN; U5.EN; Q1 backlight return path via display LED+ (panel LED anode) |
| `VBAT` | U2.BAT → C8 10 µF → F1 (PTC 3 A) → J2.1 (battery +) ; U3.CELL (MAX17048) |
| `GND` | J2.2 (battery −), all grounds, J1 shell via R 1 MΩ ∥ C 4.7 nF |
| `ILIM` | U2.ILIM → R_ILIM† (hardware input limit ≈ 500 mA) → GND |
| `3V3` | U5 (TPS63802) VOUT → C9/C10 2×22 µF; FB divider R 1 MΩ†/ 221 kΩ†; L2 0.47 µH between L1/L2 pins |
| `LCD_VDD` | U6 TPS22917 OUT → display VDD, C11 1 µF; U6.IN ← `3V3`; U6.ON ← GPIO13 (100 kΩ pull-down) |

## MCU (U1 ESP32-S3-WROOM-1-N16R8)

| Pin (GPIO) | Net | Notes |
|---|---|---|
| 3V3 | `3V3` | C12 22 µF + C13 0.1 µF at the module |
| EN | `EN` | 10 kΩ to 3V3, 1 µF to GND, test pad TP_EN |
| IO0 | `BOOT` | 10 kΩ to 3V3, test pad TP_BOOT |
| IO1 | `PWR_BTN_N` | 100 kΩ to 3V3, 10 nF to GND, SW57 to GND, D2 BAT54 cathode→ node / anode → U2.QON |
| IO2 | `KEY_INT_N` | U4.INT, 10 kΩ to 3V3 |
| IO4 / IO5 | `CC1_S` / `CC2_S` | 10 kΩ series from J1.A5 / J1.B5 (CC1/CC2); J1.A5/B5 also 5.1 kΩ to GND (Rd) |
| IO6 | `CHG_INT_N` | U2.INT, 10 kΩ to 3V3 |
| IO7 | `FG_ALRT_N` | U3.ALRT, 10 kΩ to 3V3 |
| IO9–IO12, IO14 | `LCD_DC`, `LCD_CS`, `LCD_MOSI`, `LCD_SCLK`, `LCD_RST_N` | to display FPC J3; 33 Ω series on SCLK; RST 10 kΩ to LCD_VDD |
| IO13 | `LCD_PWR_EN` | U6.ON |
| IO17 / IO18 | `I2C_SDA` / `I2C_SCL` | 2.2 kΩ to 3V3; U2, U3, U4, (U8, U9 DNP) |
| IO19 / IO20 | `USB_DN` / `USB_DP` | U7 USBLC6-2SC6 → J1 D−/D+ (A7/B7, A6/B6 paired) |
| IO21 | `LCD_BL_PWM` | Q1 AO3400A gate via 100 Ω, 100 kΩ gate pull-down; drain ← panel LED cathodes; panel LED anode ← `VSYS` via R_BL† |
| IO38 | `KEY_RST_N` | U4.RESET, 10 kΩ to 3V3 |
| IO39–IO42 | JTAG | test pads only |
| IO43 / IO44 | `U0TXD` / `U0RXD` | test pads only |
| IO47 | `BUZZER` | Q2 AO3400A gate via 100 Ω, 100 kΩ pull-down; LS1 between `3V3` and drain, D3 across LS1 |
| IO48 | `STATUS_LED` | LED2 (green) + 4.7 kΩ to GND |
| IO3, IO45, IO46 | — | not connected (strapping pins, internal defaults) |

## Peripherals

| Ref | Part | Connections |
|---|---|---|
| U2 | BQ25895RTWR | I²C 0x6A; STAT → LED1 (amber) + 2.2 kΩ to `VSYS`; OTG → GND (boost disabled); CE → GND (charging enabled by default); DSEL NC; D+/D− NC (not used, AUTO_DPDM disabled); QON ← D2; thermal pad → GND (≥ 9 vias) |
| U3 | MAX17048G+T10 | I²C 0x36; CELL ← `VBAT` (after F1); VDD ← `VBAT` with 1 µF; CTG, QSTRT → GND |
| U4 | TCA8418RTWR | I²C 0x34; VCC ← `3V3` + 0.1 µF; ROW0–ROW5, COL0–COL9 → switch matrix (HARDWARE.md §4.5); ROW6/7 NC |
| U5 | TPS63802DLAR | as above; MODE → GND (power-save mode at light load) |
| U7 | USBLC6-2SC6 | I/O1/I/O2 on D+/D−, VBUS pin ← `VBUS`, GND |
| J1 | USB4105-GF-A | VBUS, GND, CC1/CC2 (5.1 kΩ Rd each), D+/D− (both orientations tied), SBU NC, shield as above |
| J2 | JST S3B-PH-SM4-TB | 1 = BAT+, 2 = BAT−, 3 = NTC |
| J3 | 0.5 mm FPC (panel-specific) | LCD_VDD, GND, SCLK, MOSI, CS, DC, RST, LED+, LED− (per panel datasheet) |
| SW1–SW56 | tactile 4.2×3.2 mm | matrix; SPACE uses two switches in parallel (SW44a/b) |
| SW57 | right-angle side switch | `PWR_BTN_N` |
| U8 (DNP) | TMP102 | I²C 0x48 |
| U9 (DNP) | ATECC608B UDFN-8 | I²C 0x60 (Rev C secure element option) |

## Test points (pogo fixture, 2.54 mm grid, bottom side)

`TP_3V3, TP_VSYS, TP_VBAT, TP_VBUS, TP_GND×3, TP_EN, TP_BOOT, TP_TXD, TP_RXD,
TP_SDA, TP_SCL, TP_MTCK, TP_MTDO, TP_MTDI, TP_MTMS, TP_KEYINT, TP_CHGINT`
