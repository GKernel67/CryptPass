# CryptPass — Threat Model

Version 1.0 (Phase 1). Written **before** implementation and updated after the
security audit ([SECURITY_AUDIT.md](SECURITY_AUDIT.md)).

Encrypting the database does **not** make the device secure on its own. This
document lists what we protect, from whom, how, and — just as important —
what we do **not** protect against.

---

## 1. Assets

| ID | Asset | Sensitivity | Where it lives |
|---|---|---|---|
| A1 | Credentials (passwords, notes, protected custom fields) | Critical | Flash (encrypted, wrapped KDBX); PSRAM while unlocked (password/notes/protected fields additionally encrypted under a per-session RAM key) |
| A2 | Entry metadata (titles, usernames, URLs, tags, group names) | High | Same as A1, but plaintext in PSRAM while unlocked (needed for listing/search) |
| A3 | Master password | Critical | Only in the keypad input buffer (internal SRAM) during unlock; wiped immediately after KDF |
| A4 | Transformed key T = KDF(composite key) and derived KDBX keys | Critical | Internal SRAM secure buffer while unlocked; wiped on lock |
| A5 | Device-bound wrap key material (HMAC eFuse key) | Critical | eFuse BLOCK_KEYx, purpose HMAC_UP, read-protected; usable only through the HMAC peripheral |
| A6 | Quick-unlock blob (T encrypted under PIN+device key) | High | RTC slow memory (lost on power removal) |
| A7 | Firmware signing key (Secure Boot V2, RSA-3072) | Critical | **Off-device**, in the manufacturer's offline signing HSM/air-gapped machine |
| A8 | Flash encryption key (XTS-AES-256) | Critical | eFuse, generated on-chip, never leaves device |
| A9 | Failure counter / lockout state | Medium (integrity) | NVS (encrypted in production) |
| A10 | Exported backups | Critical | User's computer / storage medium (KDBX, password-protected) |

## 2. Adversaries

| ID | Adversary | Capability | In scope? |
|---|---|---|---|
| T1 | Casual finder / thief | Has the device, keyboard, USB cable; no lab | Yes — must be fully defeated |
| T2 | Opportunistic insider (colleague, family) | Short unsupervised access, may shoulder-surf | Yes |
| T3 | Skilled hardware attacker, low budget | Opens case, reads SPI flash, UART/JTAG probing, USB fuzzing, reflashes firmware | Yes — must be defeated in production configuration |
| T4 | Lab attacker | Voltage/EM fault injection, power/EM side-channel, decapsulation | Partially — **delayed but not prevented**; security then rests on master-password entropy (§6) |
| T5 | Malicious/compromised host computer | Full control of the USB host the device is plugged into | Yes |
| T6 | Remote radio attacker | Wi-Fi/BLE in range | Yes (radios disabled → no surface) |
| T7 | Supply-chain attacker | Tampers with parts, modules, factory programming, firmware distribution | Partially (§4.18) |
| T8 | Evil-maid (repeated physical access to an unattended device, then returns it) | Replace firmware/hardware, add keylogger | Partially (§4.8, §4.18) |
| T9 | Coercion ("rubber-hose") | — | **Out of scope** (no plausible-deniability feature) |

## 3. Security assumptions

Every item below is an assumption; if it is false, the listed mitigations may fail.

| # | Assumption |
|---|---|
| AS-1 | The user chooses a master password with ≥ 50 bits of entropy (the UI estimates and warns below 50 bits, and refuses below 35 bits). |
| AS-2 | mbedTLS 3.6.x (as shipped in ESP-IDF v5.5.5), the PHC Argon2 reference code and the ESP32-S3 ROM/hardware crypto are correct. |
| AS-3 | ESP32-S3 eFuse read-protection holds against T3 (software, probing, flash dumps). Against T4 it may not hold (§6). |
| AS-4 | The production secure-boot signing key is never exposed. |
| AS-5 | The factory programming station is trusted at the time of provisioning (keys are generated on-chip, which limits what a compromised station can learn — see FACTORY_PROGRAMMING.md). |
| AS-6 | The user checks that the device is theirs and untampered (tamper-evident seal / screw paint) before entering the master password after it has been out of their control. |
| AS-7 | The host computer used for backups may be compromised; the backup file is only as safe as the master password (it's a standard KDBX file). |
| AS-8 | The hardware RNG, with the SAR-ADC entropy source enabled at boot, provides sufficient entropy to seed a CTR-DRBG (Espressif documentation; additionally mixed with keypress timing jitter). |

## 4. Threat analysis

Format: **Threat → Impact → Mitigation (prototype / production) → Residual risk.**

### 4.1 Lost or stolen device (T1)
- **Impact:** access to all credentials if unlocked; otherwise offline attack attempts.
- **Mitigations:**
  - Auto-lock (default 5 min) + lock on power-button press + lock before any sleep.
  - Locked state holds **no** decrypted data or keys in RAM (wiped; deep sleep powers down PSRAM/most SRAM).
  - Unlock requires the master password; quick-unlock PIN only after a master-password unlock since the last cold boot, and only 5 PIN attempts.
  - Brute-force delays (§4.3).
- **Residual:** if stolen **while unlocked** and before auto-lock fires, the thief has access. Users can set 30 s auto-lock.

### 4.2 Physical access by a third party (T2)
- Shoulder surfing of master password: keys are not echoed (only a count of `•`), optional "show last char" off by default. Password display auto-hides after 15 s.
- Quick peek while unlocked: the device locks on inactivity; a LOCK key is always available.
- **Residual:** a camera recording the keyboard while the user types the master password defeats all software mitigations.

### 4.3 Brute-force PIN / password guessing on the device (T1/T2)
- **Mitigations:**
  - Every guess costs one Argon2 run (≈1.5 s by default).
  - Persistent failure counter written to flash **before** the KDF runs (a power-cut cannot erase the attempt), reset only after a successful unlock.
  - Escalating delay (defaults, configurable within safe bounds):

    | Consecutive failures | Enforced delay before next attempt |
    |---|---|
    | 1–4 | none |
    | 5–9 | 30 s |
    | 10–14 | 5 min |
    | 15–19 | 30 min |
    | ≥ 20 | 60 min |

  - A pending delay is persisted; on reboot the delay restarts **in full** (power-cycling cannot shorten it).
  - Quick-unlock PIN: 5 attempts, then the PIN blob is erased and the master password is required. PIN never unlocks after cold boot.
  - The vault is **never** auto-erased (explicit design decision; a destructive wipe gives an attacker a denial-of-service lever and users lose data). Optional "wipe after N failures" is **not** implemented; see RECOVERY.md for rationale.
- **Residual:** 60 min/guess after 20 failures ≈ 8,760 guesses/year → negligible against AS-1.

### 4.4 Flash extraction (T3)
Attacker desolders or reads the SPI flash chip.
- **Prototype:** flash encryption may be **disabled** (development units). The vault is still KDBX-encrypted and wrapped; if the HMAC eFuse key has not been provisioned, the wrap is keyed from the password only → offline attack against Argon2 with device-sized parameters (weak-ish, see §6). **Do not store real credentials on development units.**
- **Production:** flash encryption (XTS-AES-256, release mode) → the dump is ciphertext under an on-chip key. Even if an attacker breaks flash encryption, the vault is wrapped with `HMAC_eFuse(T)` — every password guess requires the device's HMAC peripheral → no offline GPU attack without also extracting the eFuse HMAC key.
- **Residual:** T4 may extract eFuse keys (§6), after which the attack reduces to offline Argon2 at device-sized parameters against the master password.

### 4.5 Firmware extraction (T3)
- Firmware contains **no secrets** (no keys, no default passwords). Extraction yields only code — useful for reverse engineering, not for decrypting vaults. Open-source intent: we assume attackers have the source anyway.
- Production flash encryption also protects the firmware image.

### 4.6 Debug interfaces: JTAG (T3)
- **Prototype:** USB-JTAG enabled (development).
- **Production:** eFuses `DIS_PAD_JTAG` and `DIS_USB_JTAG` burned (flash encryption release mode also soft-disables JTAG). JTAG pins (GPIO39–42) are routed only to unpopulated test pads.

### 4.7 UART attacks (T3)
- **Production:** `ENABLE_SECURITY_DOWNLOAD` (secure download mode: only flash-write/erase of encrypted content; no memory reads) or `DIS_DOWNLOAD_MODE`; `UART_PRINT_CONTROL` / ROM log disabled; application log level `WARN` with no secrets and console on UART0 disabled (`CONFIG_ESP_CONSOLE_NONE`).
- UART0 (GPIO43/44) only on test pads, not on an external connector.
- The application never accepts commands on UART.

### 4.8 Malicious firmware (T3/T5/T8)
- **Production:** Secure Boot V2 (RSA-3072-PSS) — the ROM verifies the bootloader, the bootloader verifies the app. Unsigned images do not boot. `SECURE_BOOT_AGGRESSIVE_REVOKE` and key digest revocation available.
- Anti-rollback: `CONFIG_BOOTLOADER_APP_ANTI_ROLLBACK` with eFuse `SECURE_VERSION` → an attacker cannot install an older signed firmware with a known vulnerability once the device has run a newer one.
- USB update requires on-device confirmation on an unlocked device and displays the image version and SHA-256.
- **Evil maid:** an attacker with the signing key could install malicious firmware; without it they could replace the whole PCB with a look-alike to phish the master password. Mitigation: tamper-evident screw seals, and the device displays a user-chosen **anti-phishing phrase** only *after* a successful unlock (derived from vault contents — a fake device cannot show it). **Residual:** a hardware replacement attack can capture the master password once; the user detects it when the phrase is missing (too late for that password — user should then change the master password from a trusted device).

### 4.9 Database extraction via USB (T5)
- The export path is off by default; it needs an unlocked device, a menu action and a confirmation. What is exported is a standard password-protected KDBX file; the device-wrap layer is removed only so the backup works in KeePassXC. **Residual:** a compromised host obtains a KDBX file → offline attack against the master password (as with any KeePass backup). The export screen states this.

### 4.10 RAM inspection (T3/T4)
- Internal SRAM and PSRAM are not reachable with JTAG disabled.
- PSRAM: on ESP32-S3 external RAM accesses are encrypted when flash encryption is enabled (ESP-IDF documentation — **verify** for the final IDF version); bus probing of the octal PSRAM yields ciphertext.
- Minimise lifetime: master password buffer wiped immediately after KDF; protected fields stay encrypted in PSRAM with a per-session ChaCha20 key and are decrypted into a small internal-SRAM buffer only for display/typing, then wiped.
- Lock/sleep wipe everything; deep sleep drops PSRAM and most SRAM power.
- Core dumps disabled in production (they would write RAM to flash).
- **Residual:** cold-boot style attacks on a device seized while unlocked (T4).

### 4.11 Power-loss / brownout (all)
- A/B slots: new vault version written to the inactive slot, read back and fully verified (KDBX header HMAC + all block HMACs + wrap tag) before the generation counter commits it. Power loss at any point leaves the previous version intact (see ARCHITECTURE §6 and TEST_PLAN).
- Brownout detector enabled; writes are refused at low battery.
- Failure counter uses NVS (journaled, power-safe).

### 4.12 Battery removal (T3)
- Equivalent to power loss (§4.11). Also wipes RTC memory → quick-unlock blob lost → master password required.
- Battery removal does **not** reset the failure counter (it's in flash).

### 4.13 USB attacks on the device (T5)
- **Charge-only by default:** firmware does not read the USB-Serial-JTAG CDC channel unless the user has enabled a USB mode on an unlocked device; the input is drained and dropped otherwise.
- Protocol parser: fixed-size frames (≤ 4 KiB payload), length checks before copy, CRC-32 per frame, strict state machine, fuzz-tested on host.
- No USB mass storage, no filesystem, no HID *input* processing.
- ESD protection (USBLC6-2) and VBUS TVS on the connector; charger input OVP.
- **Residual:** the USB-Serial-JTAG peripheral itself (ROM/hardware) — production burns `DIS_USB_JTAG`; the USB-Serial-JTAG serial function remains (needed for the transfer protocol). Future: move transfer protocol to TinyUSB and disable USB-Serial-JTAG via eFuse.

### 4.14 Compromised computer connected over USB (T5)
- Cannot read vault contents: only an explicit export produces data, which is KDBX-encrypted.
- Can observe anything typed via the (future) HID-typing feature — inherent to any typing device; the user chooses per credential.
- Can send a malicious import: import requires the imported file's own password to decrypt, then a summary screen and confirmation; the old vault remains in the other slot until the new one is committed.
- Can send a malicious firmware image: rejected unless signed (production) — secure boot verification is performed by `esp_ota_end()`/bootloader.
- Can try to exhaust flash (wear) with repeated imports: every import needs a physical confirmation.

### 4.15 "Evil USB host" (charging stations, BadUSB hubs)
- Nothing is enumerated as HID or storage; default mode is charge-only. A malicious charger with over-voltage is handled by the charger IC's OVP (BQ25895 VBUS OVP) and the TVS diode.

### 4.16 Wi-Fi attacks (T6)
- The default firmware build **does not link or initialise** the Wi-Fi stack. With no RF stack running there is no surface. Settings show `Wi-Fi: OFF (not available in this build)`.

### 4.17 Bluetooth attacks (T6)
- Same as Wi-Fi: BT controller not initialised; `CONFIG_BT_ENABLED=n`.
- Future BLE-HID typing would need: LE Secure Connections, bonding only on explicit user action, numeric comparison, no GATT services exposing vault data. Separate threat-model revision required before enabling.

### 4.18 Supply chain (T7)
- **Components:** buy ESP32-S3 modules and memory from authorised distributors (Mouser/DigiKey/element14/LCSC-authorised); record lot codes.
- **Factory:** flash encryption and HMAC keys are generated **on-chip** during first boot (factory never sees them). Secure boot public-key digest burned from a signed bootloader; the private key never goes to the factory. See FACTORY_PROGRAMMING.md.
- **Distribution:** firmware releases are signed; the device refuses unsigned firmware.
- **Tamper-evidence:** a tamper-evident label across the case seam and one screw.
- **Residual:** hardware implants on the PCB (keyboard sniffer between TCA8418 and ESP32) — out of scope for a low-cost consumer device beyond tamper evidence.

### 4.19 Side channels (T4)
- Timing: MAC/tag comparisons use constant-time compare (`cp_ct_memeq`). KDF runtime does not depend on the password.
- Display emanations / acoustic keyboard emanations: out of scope.

### 4.20 Denial of service
- An attacker can always destroy the device. Protection against data loss = **user backups** (RECOVERY.md). The UI reminds users when no backup has been exported for 30 days.

---

## 5. Prototype vs production security

| Control | P0/P1 prototype (development) | Production |
|---|---|---|
| Secure Boot V2 | Off (optional "development secure boot" for testing) | **On**, RSA-3072, key in offline HSM |
| Flash encryption | Off, or *development mode* (re-flashable) | **Release mode**, XTS-AES-256 |
| NVS encryption | Off | On (HMAC-based NVS encryption) |
| HMAC eFuse key (device binding) | Off by default (burning is irreversible); can be enabled | **Provisioned on first boot** |
| JTAG | Enabled (USB-JTAG) | Disabled by eFuse |
| UART/USB ROM download | Enabled | Secure download mode (or disabled) |
| ROM/app logs | INFO level on USB console | Console disabled, ROM log disabled |
| Core dump | Off | Off |
| Anti-rollback | Off | On |
| Real credentials allowed? | **No** | Yes |

The Device Information screen reports each of these states read from eFuses at
runtime, so a user can see if they hold a development unit.

## 6. ESP32-S3 limitations — honest statement

1. The ESP32-S3 is **not** a certified secure element (no CC EAL5+, no active
   shield, no documented glitch detectors beyond the brownout detector and
   the ESP32-S3's glitch/clock monitors as described by Espressif).
2. Published research has demonstrated fault-injection attacks that bypass
   secure boot and/or recover flash-encryption keys on members of the ESP32
   family (e.g. ESP32 CVE-2019-17391; later electromagnetic fault-injection
   and side-channel work on newer family members). We **assume** a lab
   attacker (T4) can eventually defeat secure boot and flash encryption on
   the ESP32-S3 as well.
3. Consequently, against T4 with the device in hand, the last line of defence
   is: **master password entropy × Argon2 cost**. On-device Argon2 memory is
   limited to a few MiB (8 MB PSRAM), which is significantly weaker against
   GPU/ASIC cracking than KeePassXC's desktop default (64 MiB). The device
   therefore enforces a minimum password strength and recommends a 5–6 word
   diceware passphrase (≈ 64–77 bits).
4. If T4 also extracts the HMAC eFuse key, the device-binding layer adds no
   further protection (it never *reduces* protection; the Argon2 step always
   precedes the HMAC step, so no cheap password oracle exists).

## 7. Attacks mitigated vs remaining (summary)

| Mitigated (production config) | Remaining / accepted |
|---|---|
| Thief with locked device, no lab | Stolen while unlocked before auto-lock |
| Online guessing (delays + KDF) | Camera/keylogger capturing the master password |
| Flash dump → offline cracking (wrap + flash encryption) | Lab FI/SCA extraction of eFuse keys → offline Argon2 attack against weak master passwords |
| Unsigned/older firmware installation | Signing-key compromise |
| USB host reading vault | Compromised host capturing an exported backup (KDBX-protected) or HID-typed secrets |
| Radio attacks (radios not initialised) | Hardware implant / full device swap (tamper-evidence + anti-phishing phrase only detect) |
| Power loss corrupting vault | Physical destruction (→ backups) |
| Secrets in logs / crash dumps | Coercion |
