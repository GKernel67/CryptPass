# CryptPass — Bill of Materials (Rev A / P1)

Machine-readable version: [`hardware/bom/cryptpass_revA_bom.csv`](../hardware/bom/cryptpass_revA_bom.csv).

> **Price disclaimer.** Prices are **estimates** (ranges) based on typical
> distributor/marketplace pricing seen in 2025–2026 and an assumed exchange
> rate of **₹88 / US$**. They have **not** been verified against live
> quotes for this document. Always re-quote before ordering. "1 pc" = single
> quantity retail in India incl. GST where the marketplace shows it;
> "@1k" = volume pricing ex-GST from authorised distributors / LCSC.
> Import duties and shipping for single orders can add 10–40 %.

## 1. Major components

| # | Component | Recommended part | Alternative | Purpose | Approx price 1 pc (INR) | Approx @1k (INR) | Indian sourcing |
|---|---|---|---|---|---|---|---|
| 1 | **MCU** | Espressif **ESP32-S3-WROOM-1-N16R8** | ESP32-S3-WROOM-1U-N16R8 (ext. antenna); -N16R16V (16 MB PSRAM) | Application processor, crypto accelerators, eFuse security, USB | 450–700 | 330–420 | Mouser India, DigiKey India, element14 India, Robu, LCSC |
| 2 | **Display** | **3.5" IPS 480×320 ST7796S**, SPI, FPC, no touch | 2.8" IPS 320×240 ST7789; 3.5" ILI9488 (SPI 18-bit, slower) | UI | 700–1,600 (module/panel) | 420–750 (bare panel) | Robu, ElectronicsComp, Amazon India (modules); Alibaba/1688 vendors (bare panels, volume) |
| 3 | **Battery** | 1S LiPo **5000 mAh, 105080 class**, PCM + 10 kΩ NTC, JST-PH-3 | 1S2P 18650 pack (7,000 mAh, thicker); 906090 6,000 mAh | Energy storage | 650–1,300 | 330–520 (BIS-registered supplier) | Robu, Amazon India, ElectronicsComp; volume: Indian pack assemblers with BIS IS 16046 registration |
| 4 | **Charger** | TI **BQ25895RTWR** | TI BQ25601RTWR; BQ25606 (standalone) | USB charging, power-path, JEITA, ship mode | 230–380 | 140–190 | Mouser/DigiKey/element14 India, LCSC |
| 5 | **Fuel gauge** | ADI/Maxim **MAX17048G+T10** | TI BQ27441-G1 (+10 mΩ sense), MAX17055 | SoC %, voltage, rate | 200–320 | 110–160 | Mouser/DigiKey India |
| 6 | **Keypad controller** | TI **TCA8418RTWR** | direct GPIO matrix scan (no IC); ADI ADP5589 | 6×10 matrix scan, debounce, FIFO, wake | 160–260 | 90–140 | Mouser/DigiKey India |
| 7 | **Keypad switches** | 56 × SMD tactile 4.2×3.2×2.5 mm, 160 gf (C&K **PTS810 SJM 250 SMTR LFS** class) | XKB TS-1187A (5.1 mm, cheap); production: **silicone rubber keypad** + carbon pills | Key actuation | 450–1,100 (56 pcs) | 85–170 (56 pcs) / silicone keypad 35–70 | Mouser/DigiKey; LCSC; silicone keypad: Indian/Chinese rubber moulders |
| 8 | **PCB** | 4-layer FR-4, 1.6 mm, ENIG, 102 × 142 mm | 2-layer (not recommended: USB/SPI return paths, thermal) | Main board | 900–1,600 (1 of 5, incl. shipping + duty) | 120–220 | JLCPCB / PCBWay (import); Indian fabs: Lion Circuits, PCB Power, Circuit Systems India |
| 9 | **USB-C** | GCT **USB4105-GF-A** (16p, USB 2.0) | Korean Hroparts TYPE-C-31-M-12 | Charging + data | 60–120 | 12–25 | Mouser/DigiKey India; LCSC |
| 10 | USB ESD | ST **USBLC6-2SC6** | TI TPD2E2U06 | D+/D− ESD | 25–45 | 6–10 | all distributors |
| 11 | VBUS TVS | **SMF5.0A** | SMAJ5.0A | Surge on VBUS | 10–20 | 3–5 | all distributors |
| 12 | **Fan** | **None** (see THERMAL_DESIGN.md) | — | — | 0 | 0 | — |
| 13 | **Speaker/buzzer** | Magnetic buzzer **MLT-8530** 8.5×8.5 mm | Murata PKLCS1212 piezo | Key click / alerts | 20–45 | 6–10 | Robu, LCSC |
| 14 | **Flash** | Inside module (16 MB) | External flash not needed | Firmware + vault | 0 | 0 | — |
| 15 | **Regulator 3.3 V** | TI **TPS63802DLAR** buck-boost | TPS63020; TPS63001 | 3.3 V from full battery range | 190–300 | 110–170 | Mouser/DigiKey India |
| 16 | Load switch | TI **TPS22917DBVR** | Vishay SiP32431 | Display power gating | 40–70 | 20–35 | Mouser/DigiKey India |
| 17 | **Enclosure** | P1: PETG FDM (≈ 125 g) + TPU 95A keypad (≈ 12 g) | ASA/ABS; MJF PA12; production: injection-moulded PC/ABS | Housing | 400–3,000 (own printer vs service) | 90–200 (moulded, excl. tooling) | Robu/Amazon (filament); Indian print services (e.g. Karkhana-type bureaus); moulders in Pune/Chennai/Delhi-NCR |

## 2. Supporting parts (Rev A)

| Ref | Part | Qty | Notes | Est. 1 pc (INR) | Est. @1k (INR) |
|---|---|---|---|---|---|
| L1 | 2.2 µH, ≥ 4 A Isat, 4×4 mm molded (e.g. Würth 74438357022) | 1 | charger inductor | 40–80 | 10–20 |
| L2 | 0.47 µH, ≥ 3 A, 2×1.6 mm (e.g. Murata DFE201610E-R47M) | 1 | buck-boost | 30–60 | 8–15 |
| Q1, Q2 | AO3400A N-MOSFET SOT-23 | 2 | backlight, buzzer | 10–20 | 2–4 |
| D1 | BAT54 Schottky | 1 | button → QON isolation | 5–10 | 1–2 |
| D2 | 1N4148W | 1 | buzzer flyback | 3–5 | 0.5–1 |
| F1 | PTC 3 A hold, 1812 | 1 | battery lead | 15–30 | 4–8 |
| LED1/2 | 0603 amber (charge), green (unlocked) | 2 | | 5–10 | 1–2 |
| SW57 | Right-angle side tactile (TS-018 class) | 1 | power/lock | 10–30 | 3–6 |
| J1 | JST **S3B-PH-SM4-TB** (3-pin PH, SMD, side entry) | 1 | battery | 20–40 | 5–10 |
| J2 | 0.5 mm FPC connector, pin count per chosen panel (typ. 40p, bottom contact) | 1 | display | 30–60 | 8–15 |
| — | Passives: ≈ 45 × MLCC (0402/0603/0805), ≈ 30 × resistors 0402 | ~75 | | 150–300 | 40–80 |
| — | NTC divider (RT1/RT2), ILIM resistor, CC 5.1 kΩ ×2 | — | per BQ25895 datasheet calculator | incl. | incl. |
| U8 (DNP) | TMP102AIDRLR | 0 | board temperature (optional) | — | — |
| U9 (DNP) | ATECC608B-MAHDA (UDFN-8) | 0 | Rev C secure element | — | — |

## 3. Mechanical parts

| Part | Qty | Spec | Est. 1 pc (INR) |
|---|---|---|---|
| Front shell (case_top) | 1 | PETG, 0.2 mm layers, 4 perimeters | incl. in enclosure |
| Back shell (case_bottom) | 1 | PETG | incl. |
| Display bezel | 1 | PETG (matte black) | incl. |
| Keypad mat | 1 | TPU 95A | incl. |
| Battery holder / cradle | 1 | PETG | incl. |
| Display window | 1 | 1.0 mm clear PMMA/PC, laser-cut 80 × 51 mm (production: 0.7 mm chemically-strengthened glass) | 50–150 |
| Heat-set inserts M2.5 × 4 (OD 3.5 mm) | 4 | brass (case corners) | 20–40 |
| Heat-set inserts M2 × 3 (OD 3.2 mm) | 4 | brass (PCB mounts) | 20–40 |
| Screws M2.5 × 10, pan head, Torx T8 (tamper-resistant-ish) | 4 | stainless | 20–40 |
| Screws M2 × 4 | 4 | stainless | 10–20 |
| PET/Kapton insulating sheet 0.2 mm, 55 × 85 mm | 1 | battery isolation | 20–40 |
| Foam pad 0.5 mm, 50 × 80 mm (PU, adhesive one side) | 1 | battery back cushion | 20–40 |
| Rubber feet 8 mm | 4 | back shell | 20–40 |
| Tamper-evident label | 1 | void-pattern | 5–15 |

## 4. P0 bench prototype kit (Option A)

| Item | Part | Est. INR |
|---|---|---|
| Dev board | ESP32-S3-DevKitC-1-N16R8 (genuine or clone) | 900–2,000 |
| Display | 3.5" ST7796S SPI module (red PCB, 480×320) | 900–1,600 |
| Keypad controller | Adafruit TCA8418 breakout (PID 4918) or bare IC on adapter | 700–1,100 |
| Fuel gauge | Adafruit MAX17048 breakout (PID 5580) | 600–1,000 |
| Charger (bench only) | USB-C TP4056 + DW01 module (1 A) | 60–150 |
| Battery | 5000 mAh 1S LiPo with PCM | 650–1,300 |
| Keys | 12 × 12 mm tactile switches ×20 + perfboard (subset matrix) | 150–300 |
| Wires, breadboard | — | 200–400 |
| **Total** | | **≈ 4,100–7,850** |
