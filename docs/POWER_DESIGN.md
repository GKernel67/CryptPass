# CryptPass — Power Design

All figures are **engineering estimates from datasheet typical values**
(marked *verify*) and must be confirmed with measurements on P0/P1 hardware
(TEST_PLAN.md §H-PWR). Nothing below assumes 100 % usable battery energy.

## 1. Architecture

```
USB-C VBUS 5 V ──TVS──► BQ25895 ──VSYS 3.5–4.35 V──┬──► TPS63802 buck-boost ──► 3V3 (ESP32-S3, TCA8418, MAX17048, LCD logic via TPS22917)
                          │  ▲                     └──► Backlight LEDs (PWM low-side switch)
                          ▼  │ BATFET (ship mode)
                 1S LiPo 5000 mAh + PCM + NTC  ──► MAX17048 (CELL sense)
```

### 1.1 Why 1S?
| Option | Verdict |
|---|---|
| **1S (3.0–4.2 V)** | Selected: every load runs at ≤ 3.3 V (or directly from VSYS for the backlight); USB 5 V charges 1S with a simple buck charger; widest choice of cells; simplest protection. |
| 2S (6.0–8.4 V) | Needs boost charger from 5 V (or USB-PD), balancing, a buck to 3.3 V; no benefit at < 3 W loads. |
| 1S2P 18650 | Viable alternative (7,000 mAh) but cylinders force ≈ 20 mm battery bay → ~33 mm device thickness. |

### 1.2 Charger choice
| Option | Charge current | Heat at 1.8 A | Power-path | Verdict |
|---|---|---|---|---|
| TP4056 (linear) | 1 A max | (5 − 3.7) × 1 A = 1.3 W in the IC | No | Bench (P0) only |
| MCP73831 (linear) | 0.5 A | — | No | Too slow (≈ 11 h) |
| BQ24075 (linear, power-path) | 1.5 A | ≈ 2 W | Yes | Too hot |
| IP5306 (power-bank SoC) | 2.1 A | low | partly | Undocumented registers, forced 5 V boost — no |
| **BQ25895 (switching, I²C)** | up to 5 A | **≈ 0.7 W** | **NVDC** | **Selected** |
| BQ25601 (switching, I²C) | 3 A | ≈ 0.7 W | NVDC | Good cost-down alternative (no ADC) |

NVDC power-path: the system runs from USB even with a deeply discharged
battery and the charger can terminate properly while the device is on.

## 2. Rails

| Rail | Source | Range | Max load | Loads |
|---|---|---|---|---|
| VBUS | USB-C | 4.4–5.5 V (OVP 14 V) | 2.0 A (firmware cap) | BQ25895 input |
| VBAT | cell | 3.0–4.2 V | 3 A (PTC) | BQ25895 BAT, MAX17048 CELL |
| VSYS | BQ25895 | 3.5 (SYS_MIN)–4.35 V | 2.5 A | TPS63802, backlight |
| 3V3 | TPS63802 | 3.3 V ±2 % | 2 A | ESP32-S3 (≤ 500 mA peak), TCA8418, MAX17048 (logic), pull-ups, buzzer, LEDs |
| LCD_VDD | TPS22917 from 3V3 | 3.3 V | 50 mA | ST7796S logic |
| REGN | BQ25895 internal | 4.8 V | — | NTC divider bias (charger internal) |

## 3. Load budget

### 3.1 3.3 V rail (screen on, vault unlocked, radios off)

| Load | Typical current | Source / note |
|---|---|---|
| ESP32-S3 dual-core, DFS 80–160 MHz, auto-light-sleep between UI events | 25–40 mA (use **30 mA**) | ESP32-S3 datasheet active-mode tables; *verify* |
| Octal PSRAM (mostly standby + bursts) | 2–8 mA (use **5 mA**) | *verify* |
| ST7796S logic | 4–8 mA (use **6 mA**) | panel datasheet; *verify* |
| TCA8418 (scanning) | ≤ 0.1 mA | |
| MAX17048 active | 0.023 mA | datasheet |
| Status LED (unlocked indicator, 4.7 kΩ) | 0.25 mA | |
| **Total** | **≈ 41.4 mA → 0.137 W** | |

Buck-boost efficiency at 40–60 mA / VIN 3.8 V ≈ 88 % → **0.155 W** drawn from VSYS.

### 3.2 Backlight (from VSYS)

| Brightness | Current | Power @ VSYS ≈ 3.8 V |
|---|---|---|
| 100 % | ≈ 70 mA | 0.266 W |
| **50 % (default)** | ≈ 35 mA | **0.133 W** |
| 20 % (night) | ≈ 14 mA | 0.053 W |

### 3.3 Operating points (battery-side power)

| Mode | Power | Current @ 3.7 V |
|---|---|---|
| Screen on, 50 % backlight, idle UI | **0.29 W** | 78 mA |
| Screen on, 100 % backlight | 0.42 W | 114 mA |
| Unlock KDF burst (Argon2, both cores 240 MHz, PSRAM busy) | +0.25 W for ≈1.5 s → ≈ 0.54 W | 146 mA |
| Screen off, locked, **deep sleep** | ≈ 0.40 mW | **≈ 0.11 mA** (see §3.4) |
| **Ship mode** (off) | ≈ 0.07 mW | ≈ 0.02 mA |
| Peak (hypothetical Wi-Fi TX burst, radio build only) | ≈ 1.65 W | 0.45 A |

### 3.4 Deep-sleep budget (locked)

| Item | Current | Note |
|---|---|---|
| ESP32-S3 deep sleep, RTC memory + EXT1 wake | 8 µA | datasheet typ.; *verify* |
| TPS63802 quiescent | 11 µA | datasheet typ. |
| TCA8418 idle (waiting for key) | ≤ 20 µA | *verify on P0* |
| MAX17048 hibernate | 4 µA | datasheet |
| BQ25895 battery-only, BATFET on, ADC off | ≈ 60 µA | *verify* — largest item |
| Cell PCM | ≈ 5 µA | cell-vendor spec |
| TPS22917 leakage (display off) | < 1 µA | |
| **Total** | **≈ 109 µA** | |

## 4. Battery energy and runtime

```
Nominal energy          = 3.7 V × 5.0 Ah                       = 18.5 Wh
Usable above 3.40 V cut = 18.5 Wh × 0.95                        = 17.6 Wh
Planning margin (cell tolerance, temperature, self-discharge) × 0.90
Usable (new cell)       ≈ 15.8 Wh
Usable (end-of-life, 80 % capacity after ~500 cycles) ≈ 12.6 Wh
```

### 4.1 Continuous runtimes

| Mode | New cell | End-of-life |
|---|---|---|
| Screen on, 50 % backlight | 15.8 / 0.29 ≈ **54 h** | 12.6 / 0.29 ≈ 43 h |
| Screen on, 100 % backlight | 15.8 / 0.42 ≈ **38 h** | 30 h |
| Locked, deep sleep | 15.8 Wh / 0.40 mW ≈ 39,500 h (4.5 years) → **limited by LiPo self-discharge (≈ 2–3 %/month) to ~1–2 years** | |

### 4.2 Usage profiles

Per unlock session: screen-on time + one KDF (0.25 W × 1.5 s = 0.375 J) +
deep-sleep wake/boot (≈ 0.3 s × 0.3 W = 0.09 J).

| Profile | Screen-on / day | Unlocks / day | Energy / day | Days per charge (new) |
|---|---|---|---|---|
| Light | 5 min | 10 | 0.29 W × 5/60 h + 10 × 0.47 J + 24 h × 0.40 mW = 0.024 + 0.0013 + 0.0096 = **0.035 Wh** | ≈ 450 → **self-discharge-limited (months)** |
| Typical | 15 min | 20 | 0.0725 + 0.0026 + 0.0096 = **0.085 Wh** | ≈ **185 days** (practically 3–5 months incl. self-discharge) |
| Heavy | 2 h | 60 | 0.58 + 0.0078 + 0.0096 = **0.60 Wh** | ≈ **26 days** |

## 5. Charging

| Source (detected via CC) | IINLIM set | Input power | Charge current (VBAT ≈ 3.8 V, η ≈ 90 %) | Time to full |
|---|---|---|---|---|
| USB default (500 mA) | 500 mA | 2.5 W | ≈ 0.55 A (after system load) | ≈ 8.5–9 h |
| USB-C 1.5 A | 1.5 A | 7.5 W | 1.78 A | ≈ 3.1 h |
| USB-C 3.0 A | 2.0 A (policy cap) | 10 W | **1.8 A (ICHG limit)** | **≈ 3.0 h** |

Calculation for the 1.8 A case: constant-current phase carries ≈ 85 % of
capacity: 0.85 × 5,000 mAh / 1,800 mA = 2.36 h; constant-voltage taper to
ITERM = 128 mA adds ≈ 0.6–0.8 h → **≈ 3.0 h**.

ICHG 1.8 A = 0.36 C — within all 1C-rated pouch cells and the JST-PH
connector's 2 A rating.

### 5.1 Battery temperature management (JEITA via BQ25895 TS + NTC)

| Battery temperature | Charger behaviour | Firmware behaviour |
|---|---|---|
| < 0 °C | Charging suspended | "Too cold to charge" |
| 0–10 °C | ICHG reduced (20 % setting) | — |
| 10–45 °C | Normal | — |
| 45–60 °C | VREG reduced by 200 mV | Backlight capped at 50 %, warning icon |
| > 60 °C | Charging suspended | Lock, warn, shut down if > 65 °C and discharging |

Discharge limits (cell spec): −20 … 60 °C.

## 6. Battery protection layers

1. **Cell PCM** (on the pack): overcharge (~4.28 V), over-discharge (~2.8 V), over-current, short circuit.
2. **3 A PTC** (resettable fuse) in series with the pack lead on the main PCB.
3. **BQ25895**: VBUS OVP, battery OVP, thermal regulation (120 °C), safety timer (12 h), JEITA, watchdog-reset to safe defaults.
4. **Firmware**: ship mode at ≤ 3 % SoC / 3.35 V; refuses firmware update/import below 30 % unless charging.
5. **Mechanical**: battery bay with 1.0 mm clearance per side and 0.8 mm swelling allowance, no sharp edges, PET/Kapton insulator between PCB bottom and pouch, no screws or bosses over the pouch.

## 7. Power states (firmware)

| State | Display | CPU | PSRAM | Vault | Exit |
|---|---|---|---|---|---|
| ACTIVE | on | DFS 80–240 MHz | on | locked/unlocked | inactivity |
| DIM (after 30 s idle when unlocked) | 20 % | as ACTIVE | on | unchanged | any key |
| LOCKED-IDLE (lock screen visible) | on | as ACTIVE | on | **locked (wiped)** | 30 s → DEEP SLEEP |
| DEEP SLEEP | off (unpowered) | off | off | locked | key / power button / charger INT |
| SHIP (power off) | off | off | off | locked | power button long press / USB plug |

Auto-lock always happens **before** entering any sleep state.
