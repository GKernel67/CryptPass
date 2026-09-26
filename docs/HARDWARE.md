# CryptPass — Hardware Architecture

Phase 2 deliverable. Covers architecture options, MCU selection, display,
keypad, battery/power (summary — detail in [POWER_DESIGN.md](POWER_DESIGN.md)),
the block diagram, PCB strategy and the subsystem-level schematic
description.

> **Status:** the electrical design is specified here to netlist level
> (`hardware/schematic/NETLIST.md`). It has **not** yet been captured in an EDA
> tool, laid out, or fabricated: schematic capture, PCB layout, and Gerbers are
> **NOT IMPLEMENTED** (see `hardware/pcb/README.md`). All part numbers must
> be re-checked against current datasheets and stock before ordering.

---

## 1. Candidate system architectures

| | **Arch A — "Single-board handheld"** (selected) | Arch B — "Module stack" | Arch C — "Secure-element companion" |
|---|---|---|---|
| Summary | One 4-layer main PCB carries the ESP32-S3 module, power, keypad switches and the display FPC connector. | Dev board + separate keyboard PCB + power PCB, joined by cables/headers. | Arch A + a secure element (e.g. Microchip ATECC608B / NXP SE050) that stores a key-wrapping secret and enforces a PIN counter in hardware. |
| Security | Good (ESP32-S3 eFuse/HMAC device binding) | Same MCU security; more exposed interconnects (easy to probe keypad lines) | Best: attempt counter and wrap secret inside a tamper-resistant chip |
| Thickness | ≈ 25 mm | ≈ 32–36 mm (headers + stacked boards) | ≈ 25 mm |
| Cost (1k) | Lowest | Higher assembly labour | + ₹120–250 per unit, extra firmware complexity |
| Serviceability | Board + battery replaceable | Very modular | As A |
| Risk | PCB respin needed for keyboard change | Connector reliability, drop resistance | Driver maturity, SE provisioning in factory |
| Verdict | **Selected for P1/production** | Used only as **P0 bench prototype** | Recommended **future revision (Rev C)** — footprint reserved (DNP) on Rev A |

Why not a secure element now? It meaningfully raises the bar against T4
(lab) attackers, but it requires factory key provisioning, a second
cryptographic trust anchor and a larger security review. The Rev A PCB keeps
an unpopulated SOIC-8/UDFN-8 footprint on the I²C bus (ATECC608B-compatible
pin-out) so this can be added without a layout change.

## 2. MCU selection

### 2.1 ESP32 variant comparison

| | ESP32 (classic) | ESP32-S2 | **ESP32-S3** | ESP32-C3 | ESP32-C6 | ESP32-P4 |
|---|---|---|---|---|---|---|
| CPU | 2× LX6 240 MHz | 1× LX7 240 MHz | **2× LX7 240 MHz** | 1× RV32 160 MHz | 1× RV32 160 MHz | 2× RV32 400 MHz |
| SRAM | 520 KB | 320 KB | **512 KB** | 400 KB | 512 KB | 768 KB |
| PSRAM | up to 8 MB (quad) | up to 8 MB (quad) | **up to 8–16 MB octal** | none | none | up to 32 MB |
| Native USB | no | OTG FS | **OTG FS + USB-Serial-JTAG** | USB-Serial-JTAG | USB-Serial-JTAG | OTG HS/FS |
| Radio | Wi-Fi 4 + BT classic/BLE | Wi-Fi 4 | Wi-Fi 4 + BLE 5 | Wi-Fi 4 + BLE 5 | Wi-Fi 6 + BLE 5 + 802.15.4 | **none** (needs companion) |
| Flash encryption | AES-256 (legacy scheme) | XTS-AES-128/256 | **XTS-AES-128/256** | XTS-AES-128 | XTS-AES-128 | XTS-AES-128/256 |
| Secure boot | V1/V2 (V3 silicon) | V2 RSA | **V2 RSA-3072** | V2 RSA | V2 RSA/ECDSA | V2 RSA/ECDSA |
| HMAC / DS peripherals | no | yes | **yes** | yes | yes | yes + key manager |
| Known published physical attacks | Several (FI on secure boot & eFuse, SCA on FE) | — | assume FI feasible (see THREAT_MODEL §6) | EMFI advisory published | EMFI advisory published | newer, less studied |
| Argon2 memory available | ~4 MB (quad PSRAM) | ~4 MB | **~6 MB** (8 MB octal PSRAM) | < 250 KB | < 300 KB | > 16 MB |
| Frame buffer 480×320×16 bpp (300 KB) | PSRAM | PSRAM | **PSRAM** | no | no | yes |
| Module availability in India | excellent | good | **excellent** (Robu, Mouser/DigiKey/element14 IN) | excellent | good | limited |

### 2.2 Decision: ESP32-S3

**Why ESP32-S3**:
1. **PSRAM** (8 MB octal) — enables Argon2 with meaningful memory (≈ 4–6 MiB), a full frame buffer, and a decrypted-vault arena for ~2,000 entries. C3/C6 cannot do this.
2. **HMAC peripheral with read-protected eFuse key** — used for device-binding of the vault (THREAT_MODEL §4.4) and the quick-unlock PIN.
3. **XTS-AES-256 flash encryption + Secure Boot V2 + anti-rollback** — production-grade (within MCU limits).
4. **Native USB** — CDC for the transfer protocol today and USB HID keyboard typing tomorrow (C3/C6 only have USB-Serial-JTAG, no HID).
5. Mature ESP-IDF support, huge availability in India, low cost.

**Why not ESP32-P4?** More headroom and a key manager, but no radio (fine for
us), higher cost, fewer modules, and less mature ecosystem. It is the
candidate for a future "Pro" revision.

**Module:** `ESP32-S3-WROOM-1-N16R8` (16 MB quad flash, 8 MB octal PSRAM @3.3 V,
PCB antenna). Alternative: `ESP32-S3-WROOM-1U-N16R8` (external antenna connector),
`ESP32-S3-WROOM-1-N16R16V` (16 MB 1.8 V PSRAM — doubles Argon2 memory; note
GPIO47/48 become 1.8 V-domain).

## 3. Display selection

### 3.1 Comparison

| Option | Resolution | Typ. power (panel + BL) | Sunlight | Refresh | Cost (INR, est.) | ESP32 fit | Verdict |
|---|---|---|---|---|---|---|---|
| 2.4" TFT (ILI9341, TN) | 320×240 | 0.15–0.25 W | poor | 30–60 fps SPI | ₹350–600 | trivial | Too small for comfortable text; TN viewing angles |
| 2.8" TFT/IPS (ILI9341/ST7789) | 320×240 | 0.2–0.3 W | fair | 30–60 fps | ₹450–900 | trivial | Good fallback; 40×15 text grid |
| 3.0" IPS | 400×240 / 360×640 | 0.25–0.35 W | fair | 20–40 fps | ₹800–1,500 | varies, fewer sources | Uncommon sizes → supply risk |
| **3.5" IPS (ST7796S)** | **480×320** | **0.25–0.45 W** | **fair** | **~30 fps full-frame @80 MHz SPI** | **₹900–1,600 (module) / ₹450–800 bare @1k** | **excellent (SPI, many drivers)** | **Selected** |
| OLED 2.4–2.8" (SSD1322/SSD1309) | 256×64 / 128×64 | 0.05–0.3 W (content-dependent) | good | fast | ₹900–2,000 | fine | Too few pixels; burn-in with static menus |
| AMOLED 1.8–2.4" (QSPI) | 368×448 | 0.1–0.4 W | good | fast | ₹1,500–3,000 | QSPI driver, supply | Attractive but costlier, tiny text |
| e-paper 2.9–4.2" | 296×128 – 400×300 | ~0 W static | **excellent** | 0.3–2 s full refresh, ghosting | ₹1,500–3,500 | OK | Search-as-you-type and scrolling feel sluggish; partial-refresh ghosting; keeps **passwords visible on an unpowered screen** (must be explicitly cleared) |

"Touch capability": we deliberately choose **no touch** — every function is
reachable from the keypad, touch adds a controller, power, cost, and smudge
traces that can reveal PIN patterns.

### 3.2 Decision: 3.5" IPS 480×320, ST7796S, 4-wire SPI

- **Text density:** 60 × 20 characters at 8 × 16 px; 40 × 13 at 12 × 24 px for passwords.
- **IPS**: wide viewing angles (but also readable by bystanders — the UI hides secrets by default).
- **SPI at 80 MHz**: 480×320×2 B = 307,200 B → 30.7 ms per full frame; UI flushes only dirty rectangles (typically < 5 ms).
- **Power:** backlight dominates (≈ 4–6 white LEDs, ≈ 60–80 mA @ ~3.1 V at 100 %). PWM-dimmed, default 50 %.
- **Mechanical (bare panel, typical):** outline ≈ 55.3 × 84.5 × 2.6 mm (with backlight), active area ≈ 48.96 × 73.44 mm, FPC ≈ 40 pin / 0.5 mm pitch (varies by vendor — the P1 PCB footprint must follow the purchased panel's drawing).
- **Prototype:** red-PCB 3.5" SPI ST7796S modules (≈ 98 × 56 mm incl. header) — used only on the P0 bench; P1 uses the bare FPC panel.

## 4. Keypad

### 4.1 Options evaluated

| Option | Pros | Cons |
|---|---|---|
| Direct GPIO per key | simplest firmware | needs ~55 GPIOs — impossible |
| GPIO matrix scan (6×10) | no extra IC | 16 GPIOs, CPU wake-ups for scanning, software debounce, no hardware wake without all-rows-low trick |
| **I²C keypad controller (TCA8418) scanning 6×10 matrix** | 2 wires + INT, hardware debounce, 10-event FIFO, wake on key, frees GPIOs | +1 IC (~₹150–250) |
| Individual tactile switches (SMD 4.2×3.2 mm) | available, crisp feel, easy to prototype | louder; switch cost × 55 |
| Low-profile mechanical (Kailh Choc) | great feel | 15 mm pitch → device > 150 mm wide; thick |
| Silicone rubber keypad + carbon pills on PCB gold pads | standard for handhelds; cheap at volume; quiet; sealed | tooling ₹0.6–1.5 lakh; not for 1-off prototype |
| QWERTY only (BlackBerry style, numbers on FN) | compact | PINs and numbers need FN — annoying for OTP/PIN entry |
| **QWERTY + numeric row + D-pad (custom compact)** | direct digits, one-thumb navigation | 5 rows + nav cluster height |

### 4.2 Decision

**55-key custom compact layout**: numeric row + QWERTY (4 rows) + bottom
modifier row + 8-key navigation cluster, scanned by a **TI TCA8418** in a
**6 × 10 matrix**. A separate **side power/lock button** is wired directly to
a GPIO (and to the charger's QON pin), not through the matrix, so lock and
power-on keep working even if the keypad controller hangs.

- **P1 prototype:** SMD tactile switches (4.2 × 3.2 × 2.5 mm, e.g. C&K PTS810 / Alps SKRPACE010 class) under a 3D-printed **TPU keypad mat** (one-piece, flexible web, see `enclosure/openscad/keypad_plate.scad`).
- **Production:** silicone rubber keypad with carbon pills over ENIG gold interdigitated pads (switch footprints replaced by pads in Rev B).

### 4.3 Layout

```
 Nav cluster (row N, 8 keys)
 [ESC]  [MENU]        [ ▲ ]                [LOCK]
                [ ◄ ][ OK ][ ► ]
                      [ ▼ ]

 Row 1  [1][2][3][4][5][6][7][8][9][0]
 Row 2  [Q][W][E][R][T][Y][U][I][O][P]
 Row 3  [A][S][D][F][G][H][J][K][L][DEL]
 Row 4  [SHIFT][Z][X][C][V][B][N][M][.][ENTER]
 Row 5  [FN][SYM][@][    SPACE    ][-][/][,]
```

Nav cluster: `ESC`, `MENU`, `▲`, `▼`, `◄`, `►`, `OK`, `LOCK` (8 keys).
Main block: 10 + 10 + 10 + 10 + 7 = 47 keys. **Total 55 keys + 1 side button.**

FN layer (printed on key fronts): `1..0` → `! @ # $ % ^ & * ( )`;
`Q..P` → `~ \` { } [ ] < > | \\`; `A..L` → `+ = _ ; : ' " ? /`; `.` → `…`
opens SYM picker; `▲/▼` → Page Up/Down; `ESC` → **LOCK**; `DEL` → clear
field. SYM opens an on-screen symbol grid for everything else.

### 4.4 Dimensions

| Parameter | Value |
|---|---|
| Key pitch (main block) | 10.0 mm (H) × 9.0 mm (V) |
| Keycap (main) | 8.8 × 7.6 mm, 0.6 mm corner radius |
| Space bar | 4 units: 38.8 × 7.6 mm (two switches, ganged under one cap) |
| Nav keys | 8.0 × 6.4 mm; D-pad on 8.0 mm pitch; OK 8.0 × 6.4 |
| Keycap travel | 0.25 mm switch travel + 0.3 mm TPU web |
| Actuation force | 1.6 N (160 gf) switches — BlackBerry-like |
| Main block footprint | 100 × 45 mm |
| Nav cluster footprint | 100 × 22 mm |

### 4.5 Matrix wiring (TCA8418, 6 rows × 10 cols)

| | C0 | C1 | C2 | C3 | C4 | C5 | C6 | C7 | C8 | C9 |
|---|---|---|---|---|---|---|---|---|---|---|
| **R0** | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 0 |
| **R1** | Q | W | E | R | T | Y | U | I | O | P |
| **R2** | A | S | D | F | G | H | J | K | L | DEL |
| **R3** | SHIFT | Z | X | C | V | B | N | M | . | ENTER |
| **R4** | FN | SYM | @ | SPACE | - | / | , | — | — | — |
| **R5** | ESC | MENU | ▲ | ▼ | ◄ | ► | OK | LOCK | — | — |

TCA8418 key-event code = `row * 10 + col + 1` (datasheet numbering).
Matrix pins used: ROW0–ROW5, COL0–COL9 (16 of 18). ROW6/ROW7 left free
(GPIO mode, unused).

- **Ghosting:** no diodes. All required chords are 2-key (SHIFT/FN + key) → ghost-free. Three-key rectangles can ghost; the firmware ignores events while ≥ 3 keys are down. Rev B may add diodes if silicone keypad rollover requires.
- **Debouncing:** TCA8418 hardware debounce (≈ 50 µs sampling, key must be stable for the debounce time; configurable), plus firmware rejection of release→press < 20 ms on the same key. Auto-repeat implemented in firmware (400 ms delay, 60 ms rate) for arrows and DEL only.
- **GPIO requirement:** I²C SDA/SCL (shared), KEY_INT_N, KEY_RST_N = **2 dedicated GPIOs**.
- **PCB:** switch pads on top layer; rows on inner layer 3, columns on bottom layer; keep matrix traces away from the display FPC; ESD: keypad is under a plastic mat, only ESD path is through the case seam — add 100 pF caps on the TCA8418 row lines at the connector edge if ESD testing fails.

## 5. Battery and power (summary)

| Item | Selection |
|---|---|
| Cell | 1S Li-polymer, **5000 mAh** nominal (3.7 V, 18.5 Wh), size class **105080** (≈ 10.5 × 50 × 80 mm), with PCM (overcharge/overdischarge/overcurrent/short) and **10 kΩ NTC (B = 3435 K)**, 3-wire lead with JST-PH-3 |
| Charger | **TI BQ25895** — I²C switch-mode charger, NVDC power-path, 1.8 A default charge (0.36 C), JEITA via NTC, input current limit from USB-C CC detection, watchdog, ship mode |
| Fuel gauge | **Analog Devices/Maxim MAX17048** — ModelGauge, no sense resistor, I²C, SoC/voltage/rate |
| 3.3 V rail | **TI TPS63802** buck-boost, 2 A, ~90 % efficient at 50–300 mA |
| Protection | Cell PCM + charger OV/UV/thermal + NTC + 3 A PTC in battery lead + VBUS TVS + USB ESD |
| 5 V boost | **Not needed** (no 5 V loads; BQ25895 OTG boost left disabled) |

Details, calculations and runtime estimates: [POWER_DESIGN.md](POWER_DESIGN.md).

## 6. Block diagram

```
                                   USB-C receptacle (USB 2.0, 16-pin)
                                   |           |            |
                                 VBUS       CC1/CC2       D+/D-
                                   |           |            |
                             TVS (SMF5.0A)  5.1k Rd to GND   USBLC6-2SC6 ESD
                                   |      + ADC sense (GPIO4/5) |
                                   v                         |
                     +------------------------------+        |
                     |  BQ25895 charger / power-path |<--I2C--+-------------+
    Side button ---->| QON (ship-mode exit)          |--INT-->GPIO6        |
    (also GPIO1)     | TS <--- NTC (battery)         |--STAT->CHG LED       |
                     +-------+--------------+--------+                     |
                             | VSYS (3.5-4.35V)   | BAT                    |
                             |              +---+----+   PTC 3A            |
                             |              | 5000 mAh 1S LiPo + PCM + NTC  |
                             |              +---+----+                     |
                             |                  | CELL sense               |
                             |          MAX17048 fuel gauge --I2C----------+
                             |                  +--ALRT-->GPIO7            |
                 +-----------+--------------+                              |
                 |                          |                              |
          TPS63802 buck-boost         Backlight PWM switch                 |
             3.3 V / 2 A               (VSYS -> LEDs, N-MOSFET, GPIO21)    |
                 |                                                         |
     +-----------+----------+--------------------+                         |
     |                      |                    |                         |
 ESP32-S3-WROOM-1-N16R8   TPS22917 load switch  TCA8418 keypad ctrl --I2C---+
 (16 MB flash, 8 MB PSRAM) (GPIO13) -> LCD VDD   6x10 matrix, 55 keys
     |  |  |  |  |            |                  INT->GPIO2, RST<-GPIO38
     |  |  |  |  |       3.5" IPS 480x320 ST7796S
     |  |  |  |  +--SPI (GPIO9-12,14) -----^
     |  |  |  +---- USB D+/D- (GPIO19/20) : USB-Serial-JTAG CDC (transfer, update)
     |  |  +------- Buzzer (GPIO47, MOSFET)   Status LED (GPIO48)
     |  +---------- eFuse: FE key, SB digest, HMAC key (device binding)
     +------------- [DNP] secure element footprint on I2C (Rev C)
                    [DNP] TMP102 board temperature (I2C 0x48)
                    Test pads: UART0 (GPIO43/44), JTAG (GPIO39-42), BOOT (GPIO0), EN
```

I²C bus (400 kHz, 2.2 kΩ pull-ups to 3.3 V):

| Device | 7-bit address |
|---|---|
| TCA8418 | 0x34 |
| MAX17048 | 0x36 |
| BQ25895 | 0x6A |
| TMP102 (DNP) | 0x48 |
| ATECC608B (DNP) | 0x60 |

## 7. PCB strategy — Option A vs Option B

| | Option A: ESP32-S3 dev board + carrier PCB | Option B: custom ESP32-S3 PCB (module-based) |
|---|---|---|
| Time to first boot | Days | 3–5 weeks (layout, fab, assembly) |
| Risk | Very low (known-good USB, boot, power) | Moderate (first-time layout errors) |
| Thickness | +8–10 mm (headers + dev board) | Minimal |
| Security | Dev boards expose UART bridge, BOOT/EN buttons, and a USB-UART chip (CH343/CP2102) that stays on the bus | Only what we design in; test pads only |
| Battery/power | Dev board LDO (AMS1117-class) wastes battery and has high Iq (~5 mA) → poor standby | Buck-boost, µA-level standby |
| Cost at 1k | Higher (₹700–1,200 dev board) | Lower (₹300–400 module) |
| Manufacturability | Poor (hand wiring, headers) | Good (SMT, test fixture) |

**Decision:**
- **P0 bench prototype = Option A** (`ESP32-S3-DevKitC-1-N16R8` + breakouts on a breadboard/perfboard) — firmware bring-up only, not enclosed.
- **P1 prototype and production = Option B** — single 4-layer main PCB, ESP32-S3-WROOM-1 **module** (pre-certified RF, avoids crystal/RF layout, flash/PSRAM inside the shield can).

Using a module instead of a bare ESP32-S3 chip is kept for production as well:
it avoids RF layout/certification risk and puts flash + PSRAM inside a
shielded can (mildly harder to probe). A chip-down design only pays off at
≫ 10k units.

## 8. Prototype stages

| Stage | Hardware | Purpose |
|---|---|---|
| **S0 — Host simulator** | none | Full UI/DB/crypto on a PC (`tools/simulator`), automated tests |
| **P0 — Bench** | DevKitC-1-N16R8, 3.5" ST7796S SPI module, Adafruit TCA8418 breakout + 4×4/6×10 switch perfboard, Adafruit MAX17048 breakout, USB-C TP4056-class charger module **for bench only**, 5000 mAh LiPo with PCM | Driver bring-up, timing (Argon2 calibration), power measurements |
| **P1 — Rev A** | Custom main PCB (this document), bare FPC display, TPU keypad, PETG enclosure | Integration, drop/thermal/battery tests, security configuration dry-run |
| **P2 — Rev B** | Silicone keypad pads, DFM fixes, production test points | Pilot run (≤ 100) |

## 9. Subsystem design notes (Rev A)

### 9.1 USB-C
- 16-pin USB 2.0 receptacle (mid-mount or top-mount, e.g. GCT USB4105-GF-A / Korean Hroparts TYPE-C-31-M-12), shell to GND via 1 MΩ ∥ 4.7 nF.
- CC1/CC2: 5.1 kΩ Rd to GND each (sink). Each CC also to an ADC pin through 10 kΩ (ADC input is high-impedance; resistor limits ESD current). Firmware reads CC voltage to set BQ25895 input current limit: < 0.66 V → 500 mA (default USB), 0.66–1.23 V → 1.5 A, > 1.23 V → 3.0 A (capped at 2.0 A input by firmware policy).
- D+/D− → USBLC6-2SC6 → ESP32-S3 GPIO20/GPIO19 (22 Ω series not required on S3 — follow Espressif HW design guidelines; keep 90 Ω differential).
- VBUS → SMF5.0A TVS → BQ25895 VBUS (with 1 µF + 10 µF).
- BQ25895 DSEL/D+/D− detection **not used** (D+/D− go to the MCU only); `AUTO_DPDM_EN = 0`.

### 9.2 Charger (BQ25895RTWR)
- ILIM resistor sets **hardware** input limit to 500 mA so charging is safe even if firmware never runs; firmware raises IINLIM via I²C per CC detection.
- ICHG 1.8 A, VREG 4.208 V (option: 4.1 V "longevity" setting), ITERM 128 mA, IPRECHG 128 mA, SYS_MIN 3.5 V.
- TS: battery NTC with the datasheet's RT1/RT2 divider for JEITA thresholds (0 / 10 / 45 / 60 °C).
- Watchdog 40 s: if the MCU stops kicking it, the charger reverts to safe default parameters.
- QON: side button (through 1 kΩ) → exits ship mode on long press.
- Inductor 2.2 µH, ≥ 4 A saturation (e.g. 4×4 mm molded).
- Thermal pad stitched to inner GND planes with ≥ 9 vias.

### 9.3 Buck-boost (TPS63802DLAR)
- VIN = VSYS (3.4–4.35 V), VOUT = 3.3 V set by resistor divider, 0.47 µH inductor, 2 × 22 µF out.
- ESP32-S3 peak 500 mA (RF calibration) + display 50 mA → 2 A device has ample margin.
- EN tied to VSYS (always on while BATFET on — "off" is BQ25895 ship mode).

### 9.4 Display rail and backlight
- TPS22917 load switch (GPIO13 enable) for display VDD so the panel draws 0 µA in deep sleep.
- Backlight: panel LED anode to VSYS through the panel-specified ballast resistor, cathode via AO3400A N-MOSFET, gate from GPIO21 (LEDC 20 kHz PWM). Firmware compensates duty cycle vs. VSYS for constant brightness.

### 9.5 Fuel gauge (MAX17048G+T10)
- CELL to battery + (after PTC), GND to battery −, CTG to GND, QSTRT to GND.
- ALRT_N (open-drain) → GPIO7, alert at 5 % SoC and voltage < 3.4 V.

### 9.6 Audio / indicators
- Magnetic buzzer 8.5 × 8.5 × 3 mm via AO3400A + flyback diode on GPIO47 (LEDC PWM 2.7 kHz).
- Charge LED (amber) driven directly by BQ25895 STAT (works with MCU off).
- Status LED (green) on GPIO48 — lit while the vault is **unlocked** (hardware-visible cue).

### 9.7 Power button
- Side-actuated tactile (e.g. TS-018 right-angle) → GPIO1 (100 kΩ pull-up to 3.3 V, RC 10 nF) and via a Schottky diode (BAT54) to BQ25895 QON (so a pressed button pulls QON low; QON has an internal pull-up).
- Short press: lock / wake. Hold 2 s: power menu. Hold 10 s (hardware): BQ25895 QON long-press resets the system power (charger feature) — a hardware recovery path if firmware hangs.

### 9.8 Debug/test access
- Test pads (not connectors): EN, GPIO0/BOOT, U0TXD/U0RXD, GPIO39–42 (JTAG), 3V3, VSYS, VBAT, GND, SDA/SCL. Arranged on a 2.54 mm grid for a pogo-pin bed-of-nails fixture.
- In production the JTAG/download functions behind these pads are disabled by eFuse (THREAT_MODEL §4.6–4.7).
