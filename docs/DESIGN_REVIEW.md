# CryptPass — Final Design Review (§41)

Snapshot of the design as delivered in this repository. Every answer links to
the document that justifies it.

## Hardware

| Question | Answer |
|---|---|
| **Why ESP32-S3?** | 8 MB octal PSRAM (Argon2 memory, frame buffer, vault arena), HMAC peripheral with read-protected eFuse key (device-bound vault, PIN), XTS-AES-256 flash encryption + Secure Boot V2 + anti-rollback, native USB, dual core, mature ESP-IDF, excellent availability in India. C3/C6 lack PSRAM and USB OTG; classic ESP32 has weaker security history; P4 has no radio/ecosystem maturity yet. ([HARDWARE §2](HARDWARE.md)) |
| **Which display?** | 3.5" IPS 480×320 **ST7796S**, 4-wire SPI at 80 MHz, no touch. Best text density that fits, wide viewing angles, cheap, low GPIO count. ([HARDWARE §3](HARDWARE.md)) |
| **Which keypad?** | 55-key custom compact layout: numeric row + QWERTY + modifier row + 8-key navigation cluster (D-pad, OK, ESC, MENU, LOCK), 10.0 × 9.0 mm pitch, scanned by **TCA8418** in a 6×10 matrix; side power/lock button on its own GPIO. P1: SMD tactiles under a TPU mat; production: silicone keypad. ([HARDWARE §4](HARDWARE.md)) |
| **Which battery?** | 1S Li-polymer **5000 mAh** (18.5 Wh), 105080 class (≈ 10.5 × 50 × 80 mm), with PCM and 10 kΩ NTC, JST-PH-3, from a BIS-registered supplier. ([POWER_DESIGN](POWER_DESIGN.md)) |
| **Is cooling necessary?** | **No.** Worst realistic dissipation 1.3 W (charging + screen) → ≈ 4 K average surface rise; charger junction ≈ 65 °C at 40 °C ambient. A fan would draw as much as the whole device. No fan, no vents. ([THERMAL_DESIGN](THERMAL_DESIGN.md)) |
| **How many PCBs?** | **One** 4-layer main board (102 × 142 mm) carrying switches (top), module/power (bottom), display FPC connector. P0 bench uses a DevKitC + breakouts. |
| **How is charging handled?** | USB-C sink (5.1 kΩ Rd, CC voltage read by ADC) → **BQ25895** switch-mode charger with NVDC power path; 500 mA hardware default, raised to 1.5/2.0 A by firmware per USB-C advertisement; 1.8 A charge current; JEITA via NTC; 40 s I²C watchdog; ≈ 3 h to full. |
| **How is battery protection handled?** | Five layers: cell PCM (OV/UV/OC/short), 3 A PTC, charger OVP/thermal regulation/safety timer/JEITA, firmware policy (ship mode at 3 %, charge inhibit ≥ 55 °C, shutdown ≥ 65 °C), mechanical (swelling allowance, insulation, no bosses over the pouch). |

## Software

| Question | Answer |
|---|---|
| **Which RTOS?** | FreeRTOS (ESP-IDF v5.5.5); 5 tasks: ui, worker, input, power, usb. |
| **Which GUI framework?** | Custom lightweight renderer (RGB565 frame buffer in PSRAM, 4-bit AA DejaVu-derived fonts, band-diff flushing) — chosen over LVGL to control every copy of secret text. |
| **Which database format?** | **KeePass KDBX 4** subset (read 4.0/4.1, write 4.0); verified with pykeepass and KeePassXC 2.7.6. ([DATABASE](DATABASE.md)) |
| **Which cryptography?** | mbedTLS 3.6 (AES-256-CBC/GCM, ChaCha20, SHA-256/512, HMAC, HKDF, CTR-DRBG), PHC Argon2 reference, ESP32-S3 HMAC/AES/SHA/RNG hardware. No custom primitives. ([SECURITY §1](SECURITY.md)) |
| **How is the master password handled?** | Typed into a secure internal-RAM buffer, turned into the KDBX composite key and T = Argon2(…) on the worker, then wiped; only T (32 B) is kept while unlocked for saving; everything is wiped on lock. Never stored, never logged. |
| **How is brute force mitigated?** | Argon2 (≈ 1.5 s) per attempt; failure counter persisted **before** the KDF; delays 30 s / 5 min / 30 min / 60 min from 5 / 10 / 15 / 20 failures, restarted in full after reboot; PIN limited to 5 attempts and lost on power-off; device-bound wrap prevents offline attacks on a flash dump. No auto-wipe. |
| **How is the device locked?** | LOCK key, FN+ESC, side button, auto-lock (default 5 min), power/thermal events, before any sleep. Lock wipes the vault model, keys, clipboard, edit buffers and frame buffer; LED off; deep sleep after 30 s. |

## Mechanical

| Question | Answer |
|---|---|
| **Final dimensions?** | **108 × 150 × 25.0 mm** body, 26.2 mm over keycaps; mass ≈ 280–310 g estimated (battery ≈ 95 g, PETG shells ≈ 125 g, display 25 g, PCBA 35 g). |
| **Battery compartment?** | Rib pocket 52.7 × 82.7 mm holding a PETG cradle (0.8 mm walls, 0.3 mm air gap to the pouch, 0.5 mm floor in place of the foam layer); height 11.7 mm (10.5 mm cell + 1.2 mm swelling allowance), z = 2.5–14.2 mm, centred at (54, 70), behind the PCB. |
| **Where is the PCB?** | Full-area board 102 × 142 mm at z = 18.1–19.7 mm, screwed (4 × M2) to front-shell standoffs; switches face the keypad, all other parts on the back side above the battery. |
| **Where is the display?** | Upper front, active area centred horizontally, 3 mm from the top inner wall, behind a 1.0 mm PMMA window; panel z = 20.2–22.8 mm held by the retainer frame. |
| **Where is the keypad?** | Lower front: navigation cluster directly under the display, then 5 key rows (numeric, 3 QWERTY rows, modifier row) ending 20 mm above the bottom edge. |
| **Where is cooling?** | Passive only: charger at the bottom-right corner away from the pouch, thermal vias into two ground planes, back-shell wall above the charger without foam. |
| **Where are screws?** | 4 × M2.5 × 10 Torx from the back into heat-set inserts at the four corners (6 mm from the edges); 4 × M2 × 4 hold the PCB (standoffs at (30,8), (78,8), (5.8,95), (102.2,95)). |
| **Where is USB-C?** | Bottom edge, centred, on the PCB back side (opening 9.8 × 3.9 mm, z ≈ 16.5 mm); side power button on the right wall at y = 120 mm. |

## Economics (INR, estimates — [COST_ESTIMATE](COST_ESTIMATE.md))

| Question | Answer |
|---|---|
| **Prototype cost?** | ≈ ₹11,800–27,400 for one P1 unit (PCB minimum order and assembly dominate); BOM portion ₹3,650–7,300. |
| **100-unit cost?** | Manufacturing ≈ ₹3,800–7,400 per unit (BOM ₹2,300–3,700); ₹5,300–11,400 fully loaded with NRE. |
| **1,000-unit cost?** | Manufacturing ≈ ₹2,300–3,950 per unit (BOM ₹1,850–2,900); ₹3,200–6,300 fully loaded. |
| **Estimated retail price?** | Direct-to-consumer ₹8,999–12,999; retail ₹12,999–16,999 (incl. 18 % GST). Estimates, not market quotes. |

## Security

| Question | Answer |
|---|---|
| **What attacks are mitigated?** | Lost/stolen locked device; online guessing; flash dump → offline cracking (device-bound wrap + flash encryption); firmware replacement/downgrade (secure boot, anti-rollback); JTAG/UART debug access (eFuses); malicious USB host (off by default, confirmations, KDBX-only export); radio attacks (no radio stack); power loss during writes; secrets in logs/crash dumps; RAM persistence after lock. |
| **What attacks remain possible?** | Theft while unlocked (until auto-lock); camera/keylogger capturing the master password; hardware implant or full device swap (detected only via tamper seal / anti-phishing phrase); lab fault-injection/side-channel extraction of eFuse keys → offline Argon2 attack on a weak master password; compromised host capturing an exported backup; coercion. |
| **Limitations of the ESP32?** | Not a certified secure element; published FI/SCA research on the ESP32 family; Argon2 memory limited to ≈ 6 MiB (weaker than desktop KeePassXC defaults against GPU cracking); USB-Serial-JTAG serial function stays enabled (F-11); metadata plaintext in PSRAM while unlocked. |
| **What if physically compromised?** | Locked + production: the attacker must first defeat secure boot/flash encryption **and** extract the eFuse HMAC key before any offline guessing is possible; after that, each guess costs a full Argon2 run — a strong passphrase (≥ 64 bits) remains out of reach. Unlocked: the attacker has the vault. Evil-maid: the user should verify the tamper seal and the anti-phishing phrase; if in doubt, restore the backup on a new device and change the master password. |

## Open items before production

1. Capture schematic + lay out the Rev A PCB; build P1 units; run TEST_PLAN §2.
2. Independent security review; implement F-11 (TinyUSB CDC + disable USB-Serial-JTAG).
3. Certification path (WPC ETA decision, BIS/EPR registrations).
4. USB HID typing (optional feature) with its own threat-model revision.
