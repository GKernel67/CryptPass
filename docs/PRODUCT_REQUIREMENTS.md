# CryptPass — Product Requirements Document (PRD)

| Item | Value |
|---|---|
| Product | CryptPass — dedicated offline hardware password manager |
| Document status | v1.0 — Phase 1 baseline (architecture frozen for prototype P1) |
| Owner | Project lead (hardware/firmware/security) |
| Related | [ARCHITECTURE.md](ARCHITECTURE.md), [THREAT_MODEL.md](THREAT_MODEL.md), [HARDWARE.md](HARDWARE.md) |

Status labels used across this repository:

| Label | Meaning |
|---|---|
| **IMPLEMENTED** | Code exists, builds, and is covered by automated tests (host and/or target build). |
| **PARTIALLY IMPLEMENTED** | Code exists but has documented gaps. |
| **MOCKED** | Only a simulator/mock exists; real hardware behaviour is not implemented. |
| **REQUIRES HARDWARE** | Code exists and compiles for ESP32-S3 but has not been validated on physical hardware. |
| **NOT IMPLEMENTED** | Designed/documented only. |

---

## 1. Product vision

A pocketable, single-purpose device that stores a user's credentials in a
KeePass-compatible (KDBX 4) encrypted database, lets them find and use those
credentials using a physical keyboard and a small colour display, and never
depends on a cloud service, phone app, or network connection.

It is **not** a general-purpose computer or terminal. There is no shell, no
scripting, no app store, no browser and no filesystem exposed over USB.

### 1.1 Target users

1. Security-conscious individuals who want their password vault off their
   phone/PC and under physical control.
2. Small-office users who need a portable vault in environments where cloud
   password managers are not allowed.
3. Users who already use KeePass/KeePassXC and want a portable, hardware-backed
   copy of (a subset of) their vault.

### 1.2 Non-goals

- Not a FIDO2/U2F authenticator (possible future work, separate security review).
- Not a hardware crypto-wallet.
- Not a replacement for a certified secure element / HSM. The ESP32-S3 is a
  general-purpose MCU; see [THREAT_MODEL.md](THREAT_MODEL.md) §6 for what that
  means for physical attacks.
- No cloud sync, no accounts, no telemetry.

---

## 2. Functional requirements

Priority: **M** = must (P1 prototype), **S** = should (before production),
**C** = could (future).

### 2.1 Vault

| ID | Requirement | Prio |
|---|---|---|
| F-DB-01 | Store the vault locally in on-board flash in KDBX 4.x format (subset, see [DATABASE.md](DATABASE.md)). | M |
| F-DB-02 | Create a new vault with a master password on first boot. | M |
| F-DB-03 | Unlock with the master password (KDBX composite key, Argon2id/Argon2d/AES-KDF). | M |
| F-DB-04 | Optional quick-unlock PIN, valid only after a full master-password unlock since the last cold boot, limited attempts, device-bound. | S |
| F-DB-05 | Groups (default: Personal, Work, Banking, Email, Other) with nesting (depth ≤ 8). | M |
| F-DB-06 | Entries: Title, UserName, Password, URL, Notes, Tags, custom string fields, created/modified timestamps. | M |
| F-DB-07 | Favorites (stored as KDBX tag `Favorite` for KeePassXC interoperability). | M |
| F-DB-08 | Create / edit / delete entries and groups. | M |
| F-DB-09 | Incremental search over Title, UserName, URL, Tags (case-insensitive). | M |
| F-DB-10 | Password strength estimate for every password (heuristic, clearly labelled). | M |
| F-DB-11 | Secure password generator (8–64 chars, classes, exclude ambiguous) using CSPRNG. | M |
| F-DB-12 | Encrypted backup export and import over USB, remaining KDBX-encrypted end-to-end. | M |
| F-DB-13 | Exported backups open unmodified in KeePassXC / KeePass 2.x. | M |
| F-DB-14 | Import of KDBX 4.x files produced by KeePassXC when their KDF parameters fit device memory. | M |
| F-DB-15 | Change master password / KDF parameters. | M |
| F-DB-16 | Atomic, power-fail-safe database writes (A/B slots). | M |
| F-DB-17 | Attachments, entry history, custom icons, auto-type. | C (not supported; see DATABASE.md) |

### 2.2 Credential use

A standalone device has no clipboard shared with a computer. "Copy" in the UI
therefore means one of:

| ID | Requirement | Prio |
|---|---|---|
| F-USE-01 | **Show** the password on screen (explicit key press, auto-hide after 15 s). | M |
| F-USE-02 | Large-font, character-grouped password view for manual typing (e.g. `Xk7p Q2#m ...`). | M |
| F-USE-03 | **Type via USB keyboard (HID)** — explicit per-use confirmation, device sends keystrokes to the host. | S (NOT IMPLEMENTED in current firmware; requires TinyUSB, see USB section) |
| F-USE-04 | Internal clipboard: copy a field into the device-internal clipboard so it can be pasted into another field on the device (e.g. while editing); cleared after 30 s and on lock. | M |

### 2.3 Locking

| ID | Requirement | Prio |
|---|---|---|
| F-LOCK-01 | Auto-lock after inactivity: 30 s / 1 min / **5 min (default)** / 10 min / Never. | M |
| F-LOCK-02 | Immediate lock via dedicated LOCK key, FN+ESC, or short press of the side power button. | M |
| F-LOCK-03 | Lock wipes all decrypted material, keys, the internal clipboard and the frame buffer. | M |
| F-LOCK-04 | Brute-force protection with persistent failure counter and escalating delays that survive reboot/power loss. | M |
| F-LOCK-05 | Never auto-erase the vault on failed attempts (default). Quick-unlock PIN material *is* discarded after 5 failures (master password still works). | M |

### 2.4 Device

| ID | Requirement | Prio |
|---|---|---|
| F-DEV-01 | Battery level, charging state, time-to-empty/full, low-battery warnings (15 %, 5 %) and safe shutdown (3 %). | M |
| F-DEV-02 | Display brightness setting, key-click setting. | M |
| F-DEV-03 | Device information: firmware version, secure-boot/flash-encryption state, eFuse security summary, vault statistics. | M |
| F-DEV-04 | Wi-Fi and Bluetooth **OFF** by default; radios not initialised at all in the default firmware build. | M |
| F-DEV-05 | Firmware update over USB with signed images, on-device confirmation, rollback on failed boot, anti-rollback. | M (app side IMPLEMENTED; secure-boot enforcement is a production eFuse step) |
| F-DEV-06 | Real power-off ("ship mode") from the menu; wake by long-pressing the power button. | S |

---

## 3. Non-functional requirements

### 3.1 Security (summary — full detail in THREAT_MODEL.md / SECURITY.md)

| ID | Requirement |
|---|---|
| S-01 | No home-grown cryptographic primitives. Use mbedTLS 3.6 (bundled with ESP-IDF), the Argon2 reference implementation (PHC), and ESP32-S3 hardware peripherals (AES/SHA/HMAC/RNG) via ESP-IDF APIs. |
| S-02 | Master password never stored. Only derived keys live in RAM while unlocked, and are wiped on lock. |
| S-03 | Vault at rest = KDBX 4 (password-derived keys) **wrapped** with a device-bound key derived from the ESP32-S3 HMAC peripheral (eFuse key, not software-readable) — so a raw flash dump alone cannot be brute-forced offline. |
| S-04 | Production units: Secure Boot V2 + Flash Encryption (release mode) + JTAG disabled + secure download mode + anti-rollback. |
| S-05 | No secret ever passes through `printf`/`ESP_LOG*`; core dumps disabled in production. |
| S-06 | USB is charge-only unless the user explicitly enters a USB mode on the unlocked device; each export/import/update needs on-device confirmation. |
| S-07 | All randomness from a CTR-DRBG seeded from the hardware TRNG (boot-time SAR-ADC entropy enabled) — never `rand()`. |

### 3.2 Reliability

| ID | Requirement |
|---|---|
| R-01 | Loss of power at any instant must never destroy the last committed vault. |
| R-02 | Vault writes are verified (read back + full cryptographic check) before commit. |
| R-03 | Firmware update failure leaves the previous firmware bootable (A/B OTA + rollback). |
| R-04 | Brownout detection enabled. Firmware update and import refused below 30 % SoC unless charging. Vault saves remain allowed down to the 3 % shutdown threshold (an interrupted save is harmless thanks to A/B slots, whereas refusing a save would lose the user's edit). |

### 3.3 Usability

| ID | Requirement |
|---|---|
| U-01 | Fully operable without a touch screen, with one hand possible for navigation (D-pad + OK/ESC). |
| U-02 | Unlock-to-password-visible in ≤ 6 key presses after typing the master password (search + select + show). |
| U-03 | Unlock time ≤ 3 s on target (KDF calibrated to ≈1.5 s by default). |
| U-04 | Readable indoors and in shade; usable (reduced contrast) in direct sunlight. |
| U-05 | Minimum text height 2.5 mm (16 px font on 3.5" 480×320 ≈ 2.4 mm cap height ≈ acceptable; 24 px for passwords). |

### 3.4 Power

| ID | Requirement |
|---|---|
| P-01 | Battery ≥ 5000 mAh, 1S Li-ion/Li-polymer, with protection circuit and NTC. |
| P-02 | ≥ 30 h screen-on at 50 % backlight; ≥ 1 month typical use per charge. (Calculated: ~55 h / ~3 months, see POWER_DESIGN.md.) |
| P-03 | USB-C sink, charge current 1.8 A (≤ 2 A); full charge ≤ 3.5 h from a 5 V/1.5 A+ source. |
| P-04 | No active cooling unless analysis requires it (analysis: not required, see THERMAL_DESIGN.md). |

### 3.5 Physical

| ID | Requirement |
|---|---|
| M-01 | Target envelope 100–130 × 170–210 × 20–35 mm (targets, not constraints). Result: **108 × 150 × 25.0 mm body (26.2 mm over keycaps)** (see ENCLOSURE.md). |
| M-02 | Serviceable: battery replaceable with a screwdriver; no glue on battery. |
| M-03 | Prototype enclosure 3D-printable in PETG (shell) + TPU (keypad). |
| M-04 | Drop: survive 1 m onto hardwood (prototype goal); 1.2 m for production. |

### 3.6 Environmental

| Parameter | Value |
|---|---|
| Operating temperature | 0 °C … 40 °C (charging 0 … 45 °C battery temperature, JEITA-managed) |
| Storage | −20 °C … 50 °C (long-term storage at ~50 % SoC recommended) |
| Ingress | IP4X equivalent for prototype (no rating claimed) |

---

## 4. Constraints and decisions log (Phase 1)

| # | Decision | Rationale | Doc |
|---|---|---|---|
| D-01 | MCU: **ESP32-S3** (module ESP32-S3-WROOM-1-N16R8) | Octal PSRAM (Argon2 memory, frame buffer), native USB, HMAC/AES/SHA accelerators, XTS-AES-256 flash encryption, Secure Boot V2, dual-core. | HARDWARE.md §2 |
| D-02 | Display: **3.5" IPS 480×320, ST7796S, 4-wire SPI**, no touch | Best text density in the allowed envelope, IPS viewing angles, SPI keeps GPIO count low; touch omitted to reduce BOM, power and attack surface. | HARDWARE.md §3 |
| D-03 | Keypad: **55-key custom compact QWERTY + numeric row + D-pad**, scanned by **TCA8418** keypad controller over I²C | Full alphanumeric input for master passwords without multi-tap; hardware debouncing and FIFO; frees GPIOs; wake on key. | HARDWARE.md §4 |
| D-04 | Power: **1S 5000 mAh LiPo** + **BQ25895** switch-mode charger with power-path + **MAX17048** fuel gauge + **TPS63802** buck-boost 3.3 V | Switching charger avoids ~2.6 W heat of a linear charger at 2 A; buck-boost uses the full battery range. | POWER_DESIGN.md |
| D-05 | Cooling: **passive only, no fan** | Worst-case dissipation ≈ 1.6 W → ≈ 4 K average surface rise. A fan would consume as much power as the whole device. | THERMAL_DESIGN.md |
| D-06 | Firmware: **ESP-IDF v5.5.5**, C11, FreeRTOS, custom lightweight UI renderer | Full control over where secret strings are copied (general-purpose GUI libraries duplicate label text into their own heap buffers). | ARCHITECTURE.md |
| D-07 | Vault format: **KDBX 4.0 subset** (read 4.0/4.1; write 4.0) | Interoperability with KeePassXC/KeePass; established, reviewed format; no invented crypto. | DATABASE.md |
| D-08 | Storage: raw flash partition with **A/B slots** + CRC/SHA-256 + generation counter | Deterministic power-fail behaviour without depending on a filesystem. | ARCHITECTURE.md §6 |
| D-09 | USB data: built-in USB-Serial-JTAG CDC channel for transfer/update protocol; no mass storage | MSC would expose a FAT parser and host auto-mount behaviour; CDC with a framed protocol + on-device confirmations is a smaller surface. | SECURITY.md §7 |
| D-10 | Prototype path: **P0 bench** (DevKitC + breakouts) → **P1 custom PCB Rev A** (single 4-layer main board) | Fast firmware bring-up first; the enclosure is designed for P1/production geometry. | HARDWARE.md §8 |

---

## 5. Acceptance criteria for P1 prototype

1. `idf.py build` succeeds with the documented ESP-IDF version (CI-equivalent script in `tools/`).
2. Host test-suite passes (`tests/`), including KDBX interoperability tests against `pykeepass`.
3. Vault created on the device opens in KeePassXC after export.
4. Power interruption test (≥ 200 random cuts during save) — zero unrecoverable vaults (REQUIRES HARDWARE; simulated equivalent automated on host).
5. Unlock ≤ 3 s, measured on hardware (REQUIRES HARDWARE).
6. Enclosure prints without supports except the USB-C overhang, and all components fit per `enclosure/openscad/assembly.scad` interference check.
