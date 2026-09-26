# CryptPass — Thermal Design

**Conclusion: passive cooling is sufficient. The device has no fan.**

## 1. Heat sources

| Source | Condition | Dissipation |
|---|---|---|
| ESP32-S3 + PSRAM | UI idle (DFS) | 0.12 W |
| ESP32-S3 + PSRAM | Argon2 / full load, 240 MHz dual-core (seconds) | 0.40 W |
| ESP32-S3 RF (hypothetical radio build) | Wi-Fi TX continuous | +0.9 W (avg, TX duty-limited); BLE ≈ +0.1 W |
| Display logic | on | 0.02 W |
| Backlight | 50 % / 100 % | 0.13 / 0.27 W (≈ 85 % becomes heat in the panel) |
| TPS63802 losses | 50 mA out | 0.02 W |
| BQ25895 + inductor | charging 1.8 A, η ≈ 91 % | **0.68 W** |
| Battery I²R | 1.8 A, ≈ 100 mΩ path (cell 40 + PCM 30 + PTC/connector 30) | 0.32 W |

## 2. Enclosure heat-rejection capacity

Enclosure outer dimensions 108 × 150 × 25.6 mm:

```
A_total = 2(0.108×0.150) + 2(0.108×0.0256) + 2(0.150×0.0256)
        = 0.0324 + 0.0055 + 0.0077 = 0.0456 m²
A_eff   ≈ 70 % of A_total (device lying on a desk: back face poorly cooled) = 0.032 m²
h       ≈ 10 W/m²·K  (natural convection 4–6 + radiation 5–6, ε ≈ 0.9 for PETG/ABS)
Wall conduction: 2.2 mm PETG, k ≈ 0.2 W/m·K → R'' = 0.011 m²K/W  (vs 0.1 for the surface) → +11 %
UA ≈ 10 × 0.032 / 1.11 ≈ 0.29 W/K
```

## 3. Scenarios

| # | Scenario | P_total | ΔT_surface,avg = P/UA | Surface @ 35 °C ambient |
|---|---|---|---|---|
| 1 | Idle UI, 50 % backlight | 0.29 W | **1.0 K** | 36 °C |
| 2 | Continuous unlock/lock loop (KDF every 5 s) | 0.45 W | 1.6 K | 37 °C |
| 3 | Charging at 1.8 A, screen on 50 % | 0.29 + 0.68 + 0.32 = 1.29 W | **4.4 K** | 39 °C |
| 4 | Worst case: charging + 100 % backlight + CPU full load + Wi-Fi TX (radio build) | 0.42 + 0.28 + 1.0 + 0.9 = 2.6 W | **9.0 K** | 44 °C |

Scenario 4 is not reachable in the default firmware (radios are not
initialised); it is included as an upper bound.

### 3.1 Hot spots

- **BQ25895** (QFN-24 4×4, θJA ≈ 30–35 K/W on a 4-layer board with a stitched thermal pad; ≈ 0.45 W in the IC, the rest in the inductor):
  ΔTj ≈ 0.45 × 33 ≈ 15 K above local board; local board ≈ +6 K above internal air; internal air ≈ +4 K above ambient.
  At 40 °C ambient: **Tj ≈ 65 °C** — far below the 120 °C thermal-regulation point.
- **Battery during charge:** 0.32 W internal heating over two 50 × 80 mm faces
  (0.008 m² into foam/case) → ≈ +3–5 K. At 40 °C ambient the pack reaches
  ≈ 45 °C → JEITA "warm" band (VREG −200 mV). Acceptable and safe.
- **ESP32-S3 module:** < 0.5 W, spread by the module's ground plane; no heatsink required (Espressif specifies no heatsink for WROOM-1 up to 85 °C ambient-rated variants).

### 3.2 Layout rules that make passive cooling work

1. Charger IC + inductor at the **bottom edge**, near USB-C, **outside** the battery footprint (≥ 10 mm from the pouch edge).
2. ≥ 9 thermal vias under the BQ25895 pad into two inner GND planes (copper spreading ≈ 20–30 cm²).
3. Battery separated from the PCB by 0.2 mm PET/Kapton + 0.6 mm air gap; foam only on the back face.
4. The back shell above the charger area has a 25 × 15 mm zone with no foam (so the case wall conducts heat directly).

## 4. Why not a fan

| Criterion | 25–30 mm fan |
|---|---|
| Power | 0.2–0.5 W — **equal to or larger than the entire device's typical consumption (0.29 W)** → ≈ 40–60 % shorter screen-on runtime |
| Need | Max average ΔT ≈ 4 K in realistic scenarios |
| Ingress | Needs intake + exhaust openings → dust, liquid, ESD path |
| Acoustics | 18–25 dB(A) in a device used in quiet offices |
| Reliability | Only moving part; bearing wear |
| Security | Openings make probing of internals easier |

**Decision:** no fan, no fan footprint, no vents.

## 5. Firmware thermal policy (implemented in `thermal` module)

| Sensor | Threshold | Action |
|---|---|---|
| Battery (BQ25895 TS → NTC °C) | ≥ 50 °C | Backlight capped at 30 %, status icon |
| Battery | ≥ 55 °C while charging | Firmware disables charging (CHG_CONFIG=0) until < 45 °C (charger JEITA also acts at 60 °C) |
| Battery | ≥ 65 °C, or ≤ −20 °C while discharging | Lock vault, show warning 10 s, enter ship mode |
| ESP32-S3 die (internal sensor) | ≥ 85 °C | Lock, shut down |
| Board (TMP102, if fitted) | ≥ 70 °C | Same as battery 55 °C rule |

The thresholds are unit-tested on the host (`tests/test_thermal.c`) and
hysteresis is applied (5 K) to avoid oscillation.
