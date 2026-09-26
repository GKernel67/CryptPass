# CryptPass — Security Architecture

Companion to [THREAT_MODEL.md](THREAT_MODEL.md) (what we defend against) and
[SECURITY_AUDIT.md](SECURITY_AUDIT.md) (review findings). This document states
**how** each control is implemented, where in the code, and its status.

> Encrypting the database does not make a device secure. The security of
> CryptPass rests on: (1) the master-password entropy × KDF cost, (2) ESP32-S3
> secure boot + flash encryption + eFuse-protected device key in production,
> (3) minimising the time and places where secrets exist in RAM, and (4) a
> small, explicitly-confirmed USB surface. Each has limits, listed in §10.

## 1. Cryptographic building blocks (no home-grown primitives)

| Purpose | Algorithm | Implementation | Where |
|---|---|---|---|
| Vault file format | KDBX 4 | own format code, crypto via mbedTLS | `src/kdbx/*` |
| Password KDF | Argon2d / Argon2id (AES-KDF read/write for compatibility) | PHC reference implementation (vendored, commit in `components/argon2/UPSTREAM_COMMIT`) | `src/crypto/kdf.c` |
| Payload cipher | AES-256-CBC (HW-accelerated) / ChaCha20 | mbedTLS 3.6 | `src/crypto/crypto.c` |
| Integrity | HMAC-SHA-256 (KDBX blocks), SHA-256 | mbedTLS (SHA HW-accelerated) | |
| Device wrap | AES-256-GCM, HKDF-SHA-256, HMAC via **ESP32-S3 HMAC peripheral** (eFuse KEY4) | mbedTLS + `esp_hmac_calculate()` | `src/storage/vault_store.c`, `main/security/platform_security.c` |
| RAM protection of secrets | ChaCha20 with a per-session random key | mbedTLS | `src/db/db.c` |
| Quick-unlock PIN | HMAC(eFuse) → HKDF → AES-256-GCM, blob in RTC memory | mbedTLS + HMAC peripheral | `src/security/quickunlock.c` |
| Randomness | CTR-DRBG (AES-256) seeded from the hardware TRNG | mbedTLS `ctr_drbg` + `esp_fill_random()` | `src/crypto/rng.c` |
| Firmware authenticity | Secure Boot V2, RSA-3072-PSS | ROM + ESP-IDF bootloader | production config |
| Flash confidentiality | XTS-AES-256 flash encryption (release mode) | ESP32-S3 hardware | production config |
| Framing checksum | CRC-32 (non-cryptographic, USB frames only) | own 10-line implementation | `src/crypto/crypto.c` |

## 2. Keys and secrets — life cycle

| Secret | Created | Stored | Lifetime | Destroyed |
|---|---|---|---|---|
| Master password | typed by user | secure internal-RAM text buffer (`tf_t`) | until the unlock/create job returns | `tf_clear()`/`tf_free()` (zeroise) |
| Composite key, T | derived in the worker | worker stack → `session.T` (secure buffer, 32 B) | while unlocked | lock: `cp_secure_free()`; worker stack burned (`cp_burn_stack`) after each job |
| cipher_key / hmac_base / block keys | per read/write | stack / heap | one operation | `cp_memzero()` in the same function |
| Wrap key W | per slot operation | stack | one operation | `cp_memzero()` |
| Session key (RAM protection) | `cp_db_init()` from DRBG | secure buffer (32 B) | while unlocked | `cp_db_wipe()` |
| Decrypted field (display/copy) | on demand | `secret_buf` (internal RAM, 8 KB) | one render / one copy | `secret_wipe()` right after drawing |
| Device clipboard | user copies a field | secure buffer (512 B) | ≤ 30 s | expiry, lock, deinit |
| eFuse HMAC key (device key) | generated **on chip** at first boot (production) | eFuse KEY4, read-protected | device lifetime | never leaves the chip |
| Flash-encryption key | generated on chip by the bootloader | eFuse KEY0/KEY1, read-protected | device lifetime | — |
| Secure-boot signing key | manufacturer | offline HSM | — | never on device or factory PC |

**Lock** (`ui_lock()` → `cp_session_lock()`): pops all screens (their `leave()`
wipes edit buffers), wipes the vault model arena, arrays, session key, T,
clipboard, prompt buffers and the whole frame buffer, turns the "unlocked"
LED off, then shows the lock screen. Deep sleep after 30 s locked removes
power from PSRAM and most SRAM as well.

## 3. Unlock and brute-force protection

- `cp_session_unlock()` order: `cp_lockpolicy_begin_attempt()` **persists
  failures+1 before the KDF** → KDF → key-check value → open. A power cut at
  any point leaves the attempt counted.
- Counter reset only after the KCV proves the password (`cp_lockpolicy_success()`).
- Delays: 5→30 s, 10→5 min, 15→30 min, ≥20→60 min; restarted in full after
  reboot (tests: `t_lockpolicy`).
- No auto-erase (THREAT_MODEL §4.3 rationale). Quick-unlock PIN: 5 attempts,
  then its blob is destroyed; PIN never works after a power loss (RTC memory).
- Master-password policy at creation/change: ≥ 10 characters and ≥ 35 bits
  estimated (hard), warning below 50 bits.

## 4. Randomness

1. At boot, before any ADC use, `security_harvest_entropy_early()` enables the
   SAR-ADC entropy source (`bootloader_random_enable()`), seeds the CTR-DRBG
   from `esp_fill_random()` and mixes 512 more bytes, then disables it.
   Rationale: with Wi-Fi/BT off, Espressif documents the RNG output as only
   pseudo-random unless the SAR ADC entropy source is enabled.
2. The DRBG reseeds from `esp_fill_random()` every 256 requests and mixes
   keypress timing (low-grade, additional only).
3. Password generation uses rejection sampling (`cp_rng_uniform`), never `%`
   on raw bytes, never `rand()` (grep-audited, SECURITY_AUDIT.md).

## 5. Storage security

- **A/B slots** with header CRC, payload SHA-256, GCM tag and full KDBX
  verification **before** the commit write; the previous version always
  survives (tests: 200 random power-cut trials, `t_power_loss_*`).
- Production: `vault` and `staging` partitions flagged `encrypted` (XTS-AES-256);
  NVS encrypted with HMAC-derived keys (eFuse KEY3).
- Core dumps disabled (`CONFIG_ESP_COREDUMP_ENABLE_TO_NONE`) — a dump would
  copy RAM into flash.

## 6. Memory handling rules (enforced by review)

1. Secrets only in `cp_secure_alloc()` buffers (internal SRAM, size header,
   zeroised on free) or on the stack with explicit `cp_memzero()`.
2. PSRAM holds only: the frame buffer, the arena (plaintext metadata +
   ChaCha20-protected secrets), KDF working memory (wiped by Argon2 and again
   by `cp_large_free_wipe`), gzip/XML scratch (wiped).
3. Growing arrays copy then **wipe** the old buffer before freeing.
4. No `printf`/`ESP_LOG*` with variable data in the core; firmware logs only
   fixed strings and error codes.
5. Constant-time comparisons for MACs, tags, KCV, PIN confirmation
   (`cp_ct_equal`).
6. The display bounce buffer (internal RAM) is zeroised after each flush.
7. The worker task stack is burned after every job (`cp_burn_stack(12 KB)`);
   the UI stack is burned after each job completion.

## 7. USB

| Property | Implementation |
|---|---|
| Default | Charge-only behaviour: the CDC channel is read and **discarded** (`usb_link.c`), no parser runs. |
| Enabling | Only from the unlocked device (menu → USB transfer mode), or first-run restore on an empty device. Locking or leaving the screen disables it. |
| Surface | One framed binary protocol (`cp_xfer`), fixed max payload 4 KiB, CRC-32, strict state machine, fuzz-tested (2 M random bytes). No mass storage, no HID input, no shell. |
| Confirmation | Every `EXPORT_BEGIN`, `IMPORT_BEGIN`, `FW_BEGIN` shows a dialog; the host only gets `WAIT` until the user answers; `DENIED` otherwise. Firmware activation is a second confirmation. |
| Export | Verified (GCM + KDBX MACs) before the first byte is sent; the output is a standard password-protected KDBX file with SHA-256 trailer. |
| Import | Staged, SHA-256-checked, decrypted with the backup's own password, summarised, confirmed, then saved via the normal A/B commit. |
| Firmware | Streamed into the inactive OTA slot; SHA-256 checked; `esp_ota_end()` validates the image — with Secure Boot V2 this includes the RSA-3072 signature; anti-rollback via eFuse `SECURE_VERSION`; bootloader rollback if the new app does not reach the UI. Refused below 30 % battery unless charging. |
| While busy | Frames other than HELLO are answered `BUSY` without touching the session. |
| Hardware | USBLC6-2 ESD on D+/D−, TVS on VBUS, charger OVP. Production burns `DIS_USB_JTAG`. |
| Not implemented | USB HID "type password" (would need TinyUSB; the entry screen says so). |

## 8. Radios

The default build excludes `esp_wifi`, `wpa_supplicant`, `bt` and all network
components at the CMake level (`EXCLUDE_COMPONENTS` in `firmware/CMakeLists.txt`);
`CONFIG_BT_ENABLED=n`. The map file contains no Wi-Fi/BT symbols (verified in
the build). The Settings screen shows Wi-Fi/Bluetooth as OFF and not available.

## 9. Production configuration (sdkconfig.defaults.production)

| Control | Setting |
|---|---|
| Secure Boot V2 | `CONFIG_SECURE_BOOT_V2_ENABLED=y`, binaries signed externally (HSM) |
| Flash encryption | release mode, XTS-AES-256 |
| ROM download | secure download mode |
| JTAG | disabled (no `CONFIG_SECURE_BOOT_ALLOW_JTAG`; flash-encryption release also burns JTAG-disable eFuses) |
| Anti-rollback | `CONFIG_BOOTLOADER_APP_ANTI_ROLLBACK=y`, 16-bit field |
| NVS | encrypted, HMAC key in eFuse KEY3 |
| Device key | `CONFIG_CP_DEVICE_KEY_PROVISION=y` → eFuse KEY4 generated on chip |
| Console/logs | console none, log level WARN, bootloader WARN |
| Panic | silent reboot (no register dump) |

The Device Information screen reads all of these from eFuse at runtime and
shows **"DEVELOPMENT UNIT – no real credentials"** unless every production
control is active.

## 10. Known limitations (see THREAT_MODEL §6)

1. ESP32-S3 is not a secure element; a lab attacker with fault-injection or
   side-channel equipment should be assumed able to eventually defeat secure
   boot / flash encryption and to extract eFuse keys. Then only master-password
   entropy × Argon2 (≤ 6 MiB) protects the vault.
2. Titles/usernames/URLs are plaintext in (encrypted-in-production) PSRAM
   while unlocked.
3. Anything typed on the keyboard can be observed by a camera.
4. A compromised host receives a KDBX backup on export — protected only by the
   master password.
5. The strength meter is a heuristic estimate, not a guarantee.
6. KDF calibration and all timing figures REQUIRE HARDWARE confirmation.
