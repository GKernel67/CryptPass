# CryptPass — Manufacturing

## 1. Build stages

| Stage | Qty | Electronics | Enclosure | Keypad | Assembly | Goal |
|---|---|---|---|---|---|---|
| P0 bench | 1–3 | DevKitC + breakouts | none | perfboard switches | hand wiring | firmware bring-up, power measurements |
| P1 Rev A | 3–10 | 4-layer PCB, PCBA service (e.g. JLCPCB/PCBWay or Indian EMS) | FDM PETG | TPU mat + SMD tactile switches | hand, 45–60 min | integration, drop/thermal/battery tests |
| P2 pilot | ≤ 100 | Rev B PCB with carbon-pad keypad footprints | MJF/SLS PA12 or vacuum-cast PU | short-run silicone keypad | line assembly with fixtures | DFM, test coverage, certification samples |
| Production | 1,000+ | EMS, AOI, ICT fixture | injection-moulded PC/ABS | silicone keypad | line, ~12 min | cost, yield |

## 2. Enclosure process selection

| Process | Material | Pros | Cons | Use |
|---|---|---|---|---|
| **FDM** | **PETG** (recommended) | tough, 70–80 °C HDT, cheap, easy to print, low warp | visible layers | P1 |
| FDM | PLA | easiest | softens at ~55 °C (car dashboard!) — **not recommended** | fit checks only |
| FDM | ABS/ASA | 90–100 °C HDT, UV-stable (ASA), can be vapour-smoothed | warps, needs enclosure printer, fumes | P1 alternative |
| FDM | TPU 95A | flexible keypad mat | slow printing | P1 keypad |
| Resin (SLA/DLP) | tough/ABS-like resin | fine detail, smooth keycaps | brittle when thin, UV-sensitive | cosmetic samples, keycaps |
| SLS/MJF | PA12/PA11 | strong, no supports, isotropic, dyed black looks production-like | ₹700–1,800/set | P2 pilot (≤ 300) |
| Vacuum casting | PU (ABS-like) from silicone moulds | production-like surface/colour | ~20 shots per mould | pilot, trade-show units |
| CNC | aluminium / POM | premium, strong | ₹4,000–10,000 per set; RF-opaque aluminium (radios unused anyway) | premium edition |
| **Injection moulding** | **PC/ABS** (UL94 V-0 grade), TPE-overmould optional | ₹90–200/set, consistent, fast | tooling ₹6–15 lakh, 6–10 week lead time | ≥ ~1,000 units (break-even ≈ 950 vs MJF, COST_ESTIMATE §6) |

Move to injection moulding when (a) the design has passed P2 drop/thermal
tests with no geometry changes pending, and (b) forecast volume ≥ ~1,000
units within the tool's first year. Use aluminium soft tooling for 300–1,000.

### 2.1 FDM print settings (P1)

| Part | Material | Orientation | Layer | Walls | Infill | Supports | Time (est.) |
|---|---|---|---|---|---|---|---|
| case_top | PETG | front face down (cosmetic face on textured PEI) | 0.2 mm | 4 | 30 % gyroid | only USB-C/button openings (bridges ≤ 10 mm usually fine) | 5–6 h |
| case_bottom | PETG | back face down | 0.2 mm | 4 | 30 % | none | 3–4 h |
| display_bezel | PETG black | flat | 0.16 mm | 3 | 100 % | none | 30 min |
| battery_holder | PETG | flat | 0.2 mm | 2 | 100 % | none | 30 min |
| keypad_plate | TPU 95A | web on bed | 0.12 mm | 2 | 100 % | none | 3–4 h |

Heat-set inserts: M2.5×4 (OD 3.5) in case bosses, M2×3 (OD 3.2) in PCB
standoffs, installed at 230 °C with a flat tip, flush to −0.1 mm.

## 3. Assembly sequence (P1)

1. Insert heat-set inserts (case_top).
2. Place PMMA window (1.0 mm, protective film on) into the window pocket; tack with 2 dots of UV adhesive (optional).
3. Lay the 0.2 mm gasket, then the display (FPC to the right); place display_bezel over it onto the locating posts.
4. Lay keypad_plate (TPU) into case_top, caps into holes.
5. Fold the display FPC and connect it to J3 on the PCB; place PCB onto standoffs (switches down onto the keypad); 4 × M2×4 screws, 0.15 N·m.
6. Apply the PET insulating sheet on the PCB bottom-side battery area.
7. case_bottom: place foam pad, battery_holder, battery; route the lead through the tray slot; plug J2 (PCB) — **battery plugged last**.
8. Close; 4 × M2.5×10 Torx screws, 0.25 N·m; tamper-evident label across a screw.
9. Functional test (TEST_PLAN §H), then ship mode.

## 4. Production test coverage

| Test | Where | Covers |
|---|---|---|
| AOI + X-ray (QFN pads) | EMS | solder |
| ICT / flying probe | EMS | opens/shorts, passive values |
| Functional (bed of nails) | station | FACTORY_PROGRAMMING §4 steps 1–3 |
| Security provisioning | station | steps 4–7 |
| Final functional | end of line | display, all keys (fixture), buzzer, LEDs, charge detect, ship mode current |
| Burn-in (sample 5 %) | rack | 4 h: charge to full, 1 h screen-on loop, deep sleep current |
| Drop test (sample) | lab | 1.2 m × 6 faces onto hardwood |

## 5. Packaging (India)

Box contents: device, quick-start card (backup warning + anti-phishing phrase
explanation), warranty card, e-waste take-back info. **No charger / cable**
(reduces cost, e-waste and certification scope).

Mandatory Legal Metrology declarations on the box (§6):
manufacturer/importer name & address, country of origin, generic name,
net quantity (1 N), month/year of manufacture, MRP incl. all taxes, consumer
care contact.

## 6. Compliance / certification (India)

Legend — **Likely required** / **Potentially required** / **Depends on final implementation**.
This is an engineering assessment, not legal advice; verify with a
certification consultant before launch. **No certification has been obtained.**

| Area | Requirement | Status |
|---|---|---|
| Lithium battery | BIS CRS registration of the cell/pack to IS 16046 (Part 2) (IEC 62133-2) — normally held by the battery supplier; use only registered packs | **Likely required** |
| Battery transport | UN 38.3 test summary + MSDS for shipping (air/sea) | **Likely required** |
| Battery Waste Management Rules, 2022 | EPR registration (producer/importer of equipment containing batteries) on the CPCB portal | **Likely required** |
| E-Waste (Management) Rules, 2022 | EPR registration as producer of EEE (IT & telecom equipment category) + take-back information | **Likely required** |
| RoHS (Rule 16, E-Waste Rules) | hazardous-substance limits; supplier declarations + technical file | **Likely required** |
| Legal Metrology (Packaged Commodities) Rules, 2011 | label declarations (see §5) | **Likely required** |
| Consumer Protection (E-Commerce) Rules, 2020 | seller/country-of-origin disclosures when sold online | **Likely required** |
| GST registration & HSN classification | HSN 8471 (likely) — 18 % assumed | **Likely required** |
| BIS CRS for the device itself | Required only if the product falls into a notified category (e.g. IT equipment under IS 13252 / IS/IEC 62368-1). A dedicated password vault may be classed as IT equipment → safety test to IS/IEC 62368-1 | **Potentially required** |
| WPC Equipment Type Approval (ETA) | The ESP32-S3 contains 2.4 GHz Wi-Fi/BLE hardware. Even though firmware keeps radios off, a radio-capable product likely needs ETA (self-declaration for de-licensed 2.4 GHz band) — or choose a radio-less part (future ESP32-P4 variant) to avoid it | **Depends on final implementation** |
| TEC MTCTE | telecom equipment certification — not expected to apply to a non-networked vault; confirm | **Depends on final implementation** |
| USB-C common charger (BIS IS/IEC 62680 series) | Mandated for specified device categories (phones, laptops …) from 2025–26; follow USB-C spec anyway (5.1 kΩ Rd, proper CC handling) | **Potentially required** |
| Charger/adapter | Not supplied → no adapter certification needed | **Depends on final implementation** |
| EMC | No general Indian EMC mark for this class; needed for CE (EU), FCC Part 15 (US), UKCA if exported; pre-compliance scan recommended anyway | **Depends on final implementation** (export markets) |
| Encryption export | Mass-market cryptographic item; if exporting, check India SCOMET list (Category 8, dual-use) and destination rules (e.g. EU dual-use Annex I, US EAR 5A992 mass market) | **Depends on final implementation** |
| Data protection (DPDP Act, 2023) | The device processes personal data locally only; the company processes none. Applies to any support/registration service you run | **Depends on final implementation** |
