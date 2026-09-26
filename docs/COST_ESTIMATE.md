# CryptPass — Cost Estimate (INR)

> All values are **estimates expressed as ranges**, not quotes. Assumptions:
> ₹88/US$; component prices from [BOM.md](BOM.md); Indian GST 18 % on the
> final product (HSN classification to be confirmed with a tax advisor);
> labour ₹150–250/h fully loaded for small-batch assembly.
>
> Terms used:
> - **BOM cost** — purchased parts that end up in the product.
> - **Manufacturing cost** — BOM + PCB assembly + enclosure production + final assembly + test + packaging + inbound logistics/duties (per unit, excluding one-time NRE).
> - **Fully-loaded unit cost** — manufacturing cost + NRE amortised over the batch.
> - **Suggested retail price** — what a customer pays (incl. GST and channel margins). Section 4.

## 1. Prototype — 1 unit (P1 Rev A)

| Category | Estimate (INR) | Notes |
|---|---|---|
| Electronics (ICs, module, passives, connectors, switches) | 2,200 – 4,100 | single-quantity pricing |
| Battery | 650 – 1,300 | |
| Display | 700 – 1,600 | bare FPC panel or module |
| Keypad (TPU mat, legends) | 100 – 300 | |
| PCB fabrication | 4,500 – 8,000 | **minimum order (5 boards)** incl. shipping & customs — borne entirely by the one prototype |
| PCB assembly | 2,500 – 7,000 | PCBA service (2-board minimum, stencil, extended parts) — or ₹0 if hand-assembled with own tools |
| 3D printing | 400 – 3,000 | own printer (material only) vs. print bureau |
| Mechanical misc. (inserts, screws, window, foam, insulation) | 250 – 600 | |
| Miscellaneous (shipping of parts, spares, wire) | 500 – 1,500 | |
| **Estimated total (1 unit)** | **≈ 11,800 – 27,400** | excludes tools, test equipment, engineering time |

Plus the P0 bench kit (≈ ₹4,100–7,850, BOM.md §4) which is reusable.

In this scenario "BOM cost" ≈ ₹3,650–7,300 (electronics + battery + display +
keypad); everything else is manufacturing/NRE overhead of a one-off.

## 2. Small batch — 100 units (P2 pilot)

### 2.1 Per-unit BOM

| Item | INR / unit |
|---|---|
| ESP32-S3-WROOM-1-N16R8 | 360 – 450 |
| Display (bare panel) | 500 – 850 |
| Battery 5000 mAh (BIS-registered supplier) | 380 – 600 |
| BQ25895 | 160 – 220 |
| MAX17048 | 130 – 180 |
| TCA8418 | 100 – 160 |
| TPS63802 + TPS22917 | 155 – 230 |
| USB-C + ESD + TVS | 25 – 50 |
| 56 tactile switches | 110 – 225 |
| Buzzer, button, LEDs, MOSFETs, diodes, PTC | 50 – 100 |
| Passives + inductors | 80 – 150 |
| Connectors (battery, FPC) | 15 – 35 |
| PCB (4-layer, 100 pcs) | 250 – 450 |
| **BOM total** | **≈ 2,315 – 3,700** |

### 2.2 Manufacturing (per unit)

| Item | INR / unit |
|---|---|
| PCB assembly (double-sided SMT + hand-fit side button) | 250 – 600 |
| Enclosure (MJF/SLS PA12 or FDM farm + finishing, 5 parts) | 700 – 1,800 |
| Keypad mat (TPU print or short-run silicone) | 80 – 200 |
| Final assembly (30–45 min) | 120 – 300 |
| Testing (functional + charge/discharge + 4 h burn-in) | 100 – 250 |
| Packaging (box, insert, quick-start card; no charger/cable) | 80 – 180 |
| Inbound logistics + import duties on parts | 150 – 400 |
| **Manufacturing add-on** | **≈ 1,480 – 3,730** |

**Estimated manufacturing cost (100 units): ≈ ₹3,800 – 7,400 per unit.**

NRE for this batch (not in the unit figure): test fixture ₹30k–80k, EMC
pre-compliance ₹1–3 lakh, EPR registrations, pilot scrap ≈ 5 %.
→ If amortised over 100 units: + ₹1,500 – 4,000 per unit.

## 3. Production — 1,000 units

### 3.1 Per-unit BOM

| Item | INR / unit |
|---|---|
| ESP32-S3 module | 330 – 410 |
| Display | 420 – 700 |
| Battery | 330 – 520 |
| Charger / gauge / keypad ctrl / buck-boost / load switch | 470 – 695 |
| USB-C + protection | 20 – 40 |
| **Silicone rubber keypad** (replaces 56 switches) | 35 – 70 |
| Misc. discretes | 40 – 80 |
| Passives + inductors | 60 – 120 |
| Connectors | 12 – 30 |
| PCB | 120 – 220 |
| **BOM total** | **≈ 1,840 – 2,885** |

### 3.2 Manufacturing (per unit)

| Item | INR / unit |
|---|---|
| PCB assembly (EMS partner, India or China) | 120 – 250 |
| Injection-moulded enclosure (PC/ABS: front, back, bezel, button) + window | 90 – 200 |
| Final assembly | 60 – 150 |
| Testing (automated fixture, secure provisioning) | 50 – 120 |
| Packaging | 60 – 130 |
| Logistics / duties | 80 – 200 |
| **Manufacturing add-on** | **≈ 460 – 1,050** |

**Estimated manufacturing cost (1,000 units): ≈ ₹2,300 – 3,950 per unit.**

### 3.3 NRE (one-time, production)

| Item | INR |
|---|---|
| Injection-mould tooling (P20 steel, 3–4 tools, 1–2 cavities) | 6 – 15 lakh |
| Silicone keypad tool | 0.6 – 1.5 lakh |
| Test/programming fixtures | 0.5 – 1 lakh |
| Compliance testing & registrations (EMC, safety review, WPC ETA, EPR) | 2 – 6 lakh |
| **Total NRE** | **≈ 9.1 – 23.5 lakh** → **₹910 – 2,350 per unit over 1,000 units** |

**Fully-loaded unit cost (1,000 units): ≈ ₹3,200 – 6,300.**

## 4. Summary

| Scenario | BOM cost / unit | Manufacturing cost / unit | Fully-loaded / unit |
|---|---|---|---|
| Prototype (1) | ₹3,650 – 7,300 | ₹11,800 – 27,400 | same (NRE is the cost) |
| Small batch (100) | ₹2,300 – 3,700 | ₹3,800 – 7,400 | ₹5,300 – 11,400 |
| Production (1,000) | ₹1,850 – 2,900 | ₹2,300 – 3,950 | ₹3,200 – 6,300 |

## 5. Pricing model (India)

Worked example at 1,000 units using mid-range fully-loaded cost ₹4,500:

| Component | INR / unit |
|---|---|
| Fully-loaded manufacturing cost | 4,500 |
| Firmware/hardware development cost recovery (e.g. ₹25–40 lakh over first 2,500 units) | 1,000 – 1,600 |
| Security maintenance (3–5 years of updates, advisories, signing infrastructure) | 300 – 600 |
| Warranty reserve (1 year, 3–5 %) + returns (2–4 %) | 300 – 500 |
| Fulfilment & payment fees (D2C) | 200 – 350 |
| Customer acquisition / marketing | 500 – 1,500 |
| **Cost base before margin** | **≈ 6,800 – 9,050** |
| Brand margin 10–20 % | → ex-GST price ≈ 7,500 – 10,900 |
| + GST 18 % | |

| Channel | Estimated price (incl. GST) |
|---|---|
| **Estimated manufacturing cost** | **₹2,300 – ₹3,950** (₹3,200 – ₹6,300 fully-loaded) |
| **Potential direct-to-consumer price** | **₹8,999 – ₹12,999** |
| **Potential retail price** (distributor 10–15 % + retailer 20–30 %) | **₹12,999 – ₹16,999** |

These are estimates, not guaranteed market prices. For context only:
comparable dedicated hardware password managers are sold internationally in
roughly the US$50–150 range (not verified for this document); CryptPass is
positioned at the upper end due to its display and full keyboard.

## 6. When to move from 3D printing to injection moulding

| Volume | Recommended enclosure process | Unit cost | Tooling |
|---|---|---|---|
| 1–20 | FDM (PETG/ASA) | ₹400–3,000 | none |
| 20–300 | MJF/SLS PA12 (dyed/bead-blasted) or vacuum casting (PU from silicone moulds, ~20 shots/mould) | ₹700–1,800 | ₹15k–40k per vacuum-cast master |
| 300–1,000 | Aluminium soft tooling (P20 or 7075 prototype mould) | ₹120–300 | ₹2–5 lakh |
| > 1,000 | Hardened steel production tooling | ₹90–200 | ₹6–15 lakh |

Break-even (steel tooling vs. MJF): ₹10 lakh / (₹1,200 − ₹150) ≈ **950 units**.
