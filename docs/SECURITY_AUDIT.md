# CryptPass — Security Audit (Phase 12)

| Item | Value |
|---|---|
| Scope | `firmware/components/cryptpass_core` (portable core), `firmware/main` (ESP32-S3 platform), `firmware/sdkconfig.defaults*`, `firmware/partitions.csv`, `tools/cryptpass_cli.py` |
| Out of scope | Vendored libraries (Argon2 reference, yxml, miniz, mbedTLS, ESP-IDF) — pinned versions, upstream-reviewed |
| Method | Manual code review of every security-relevant path; automated static grep audit (`tools/security_grep.sh`); dynamic testing under AddressSanitizer + UndefinedBehaviorSanitizer; fuzzing of the KDBX parser and the USB framing; interop tests; target-binary inspection (Xtensa disassembly) |
| Auditor | project engineering team (internal review — **not** an independent third-party audit; one is required before production) |
| Result | 8 issues found and fixed during the audit; 6 accepted/open limitations documented; no open critical/high issues |

## 1. Findings

Severity: Critical / High / Medium / Low / Info.

| ID | Sev. | Area | Finding | Status / remediation |
|---|---|---|---|---|
| F-01 | **High** | Brute-force counter (`session.c`) | Early version reset the persistent failure counter on *any* non-"wrong password" unlock error (e.g. out-of-memory during the KDF). An attacker able to provoke such an error could reset the lockout. | **Fixed.** Counter is reset only after the key-check value proves the password; other errors leave the pre-incremented counter in place. Test: `t_lockpolicy`. |
| F-02 | Medium | Device key (`platform_security.c`) | Device-binding key was looked up by eFuse *purpose* (`HMAC_UP`). NVS encryption also uses an `HMAC_UP` key, so the vault wrap would silently reuse the NVS key and never provision its own. | **Fixed.** Key pinned to eFuse **KEY4** by block number; provisioning refuses if KEY4 is used otherwise. Allocation documented in FACTORY_PROGRAMMING §2. |
| F-03 | Medium | Secret lifetime (generator) | A password picked in the generator but not yet consumed by the editor survived a lock (buffer only wiped on generator exit). | **Fixed.** `gen_discard()` on editor exit and therefore on every lock. |
| F-04 | Medium | Availability (KDF) | Imported KeePass files may use millions of AES-KDF rounds; the task watchdog (core 1 idle check) could reset the device mid-unlock/import, repeatedly. | **Fixed.** AES-KDF yields every 65,536 rounds; core-1 idle watchdog check disabled (the worker runs there by design; core 0 remains watched). |
| F-05 | Low | Import (gzip) | A (password-authenticated) import file could contain a decompression bomb and keep the device busy for a very long time. | **Fixed.** Decompressed output capped at 64 MiB (`CP_ERR_LIMIT`). |
| F-06 | Info | Strength meter | Heuristic over-estimated passphrases (a 5-word phrase rated ≈ 173 bits) → false assurance. | **Fixed.** Pronounceable word runs costed as dictionary words (≈ 13 bits); passphrase now ≈ 65–70 bits. Label says "estimate". |
| F-07 | Info | Fuel-gauge driver | 16-bit register write was preceded by a stray 8-bit write (could mis-program the gauge). | **Fixed.** Single 16-bit transfer (`i2c_reg_write16be`). |
| F-08 | Info | Factory process | Provisioning verification relied on a UART log line that production builds (console disabled) never print. | **Fixed.** Uses `esptool get_security_info` + Device-information screen. |
| F-09 | Medium | RAM (accepted) | Titles, usernames, URLs, tags are plaintext in PSRAM while unlocked (needed for listing/search). | **Accepted.** Protected fields are additionally encrypted in RAM; PSRAM is encrypted in production (to be verified on hardware, TEST_PLAN H-SEC); wiped on lock; deep sleep removes power. |
| F-10 | Medium | Development builds (accepted) | Development configuration accepts unsigned firmware over USB and leaves JTAG/UART download open. | **Accepted by design for prototypes.** Device-information screen shows a red *DEVELOPMENT UNIT* banner; THREAT_MODEL §5 forbids real credentials on development units. |
| F-11 | Low | USB peripheral (open) | Production keeps the USB-Serial-JTAG *serial* function (JTAG is eFuse-disabled) because the transfer protocol uses it. The serial endpoint itself is hardware/ROM behaviour outside our control. | **Open.** Planned: move the transfer protocol to TinyUSB CDC and burn `DIS_USB_SERIAL_JTAG`. Firmware already drops all input unless USB mode is active. |
| F-12 | Low | Physical (accepted) | Keypad I²C / display SPI lines are probe-able inside the case; a hardware implant could capture the master password. | **Accepted.** Tamper-evident seal; anti-phishing phrase detects device *replacement*, not implants. |
| F-13 | Low | Platform (accepted) | ESP32-S3 fault-injection / side-channel attacks (THREAT_MODEL §6). | **Accepted.** Reduced to master-password entropy × Argon2 (≤ 6 MiB). Rev C secure-element option (ATECC608B/SE050) reserved on the PCB. |
| F-14 | Low | Time (verified) | Wall-clock time is set from the USB host (`HELLO`) or the user — unauthenticated. | **Verified harmless.** No security decision uses wall-clock time: lockout, auto-lock, reveal and clipboard timers use the monotonic clock; wall time only affects KDBX timestamps and the backup reminder. |

## 2. Checklist (PRD §31)

| Check | Result | Evidence |
|---|---|---|
| Hard-coded keys | None. Only protocol domain-separation labels (`"CPWRAP1"`, `"CPPIN1"`, HKDF info strings) and KDBX UUID constants. | `security_grep.sh` rule "no hard-coded key/password literals"; manual review of `grep -rn "0x" src/crypto src/storage` |
| Hard-coded passwords | None in firmware. Test passwords exist only in `tests/`, `tools/simulator/scripts/` and `kdbx_tool` (host-only). | grep |
| Plaintext database storage | None. Flash holds only the GCM-wrapped KDBX (slots) and the KDBX-encrypted staged import (erased after use). NVS holds settings + failure counter (no secrets). | `vault_store.c`, `scr_usb.c` |
| Plaintext logs | None. The core has no logging; firmware logs only fixed strings, error codes and the (non-secret) security state line. Production: console none, log level WARN. | `security_grep.sh` rules 2–4 |
| Unsafe printf | No `sprintf/strcpy/strcat/gets`; all `snprintf` with constant format strings and `sizeof` bounds; `-Wformat=2 -Werror` on the core. | grep + compiler flags |
| Weak RNG | No `rand()`/`random()`. CTR-DRBG seeded with SAR-ADC entropy enabled; rejection sampling for uniform choice. | `rng.c`, `t_rng` |
| Buffer overflow | Reviewed all length-carrying parsers: KDBX header (field ≤ 64 KiB, total ≤ 64 KiB), VariantDictionary (bounded key/value), HMAC blocks (≤ 2 MiB, signed-size check), inner header (key ≤ 64 B), XML content (bounded, overflow flagged), base64 (output-capacity checked), USB frames (≤ 4096, checked before copy), text fields (`tf_insert` capacity check), PIN buffer (length checked before `memcpy`), renderer (clipped). | review + ASan + fuzz |
| Integer overflow | Arena size rounding checked; array growth bounded by limits; USB `u_got + len ≤ u_size` (sizes ≤ 6 MB); slot payload length validated against slot size; block size parsed as signed and range-checked. | review, UBSan |
| Memory leaks | ASan/LSan clean across all suites; `cp_secure_live_allocations()` returns to the baseline after lock. | `test_ui`, `test_store` |
| Use-after-free | ASan clean; list index buffer freed only on screen leave; dialog text pointer valid until next prompt/wipe. | ASan |
| Race conditions | Single owner of the vault (UI task); worker only while UI is BUSY (keys ignored, USB frames answered BUSY, lock deferred, render shows only the busy screen); USB frame buffer handed over with a semaphore; I²C bus mutex; power data mutex. | review |
| Insecure firmware update | Production: Secure Boot V2 signature verified by `esp_ota_end()`, SHA-256 check, two confirmations, anti-rollback, bootloader rollback, battery ≥ 30 %. Development: unsigned accepted (F-10). | `ota.c`, `scr_usb.c`, `t_usb_firmware` |
| Debug interfaces | Production: JTAG disabled (eFuse), secure download mode, console none, silent panic, no core dump, no GDB stub. | `sdkconfig.defaults.production`, `security_grep.sh` |
| Unsafe USB handling | Input dropped unless USB mode; strict framing + CRC; state machine rejects out-of-order frames; every operation confirmed; fuzzed 2 M bytes. | `usb_link.c`, `t_xfer`, `t_usb_*` |

## 3. Automated static audit (`tools/security_grep.sh`, runs in CI)

```
ok:   no rand()/srand()/random()
ok:   no printf-family in the portable core
ok:   no logging of secret-named variables
ok:   no %s logging in firmware
ok:   no memset() used to wipe secrets
ok:   no hard-coded key/password literals
ok:   no strcpy/strcat/sprintf/gets
ok:   no core dump / GDB stub enabled
```

## 4. Dynamic testing

| Test | Result |
|---|---|
| All host suites under ASan + UBSan | 0 errors, 0 leaks |
| KDBX parser fuzz: 3,000 mutated/truncated files (header-biased), wrong key | 0 crashes; 0 accepted |
| USB framing fuzz: 2,000,000 random bytes | 0 crashes; < 5 spurious frames (all CRC-valid by chance → rejected by the state machine) |
| Power-cut fuzz: 200 random byte-level cuts during saves | vault always opens (66 previous, 134 committed) |
| Interop: pykeepass 4.x, KeePassXC 2.7.6 | pass |

## 5. Target-binary checks

- `cp_burn_stack` on Xtensa (ESP-IDF v5.5.5, `-Os`): recursion preserved
  (`call8 cp_burn_stack`, 0x130-byte frame, `mbedtls_platform_zeroize` per
  level) — the stack wipe is not optimised away.
- Map file: no `esp_wifi_*` / `esp_bt_*` symbols linked.
- Stack protector (`-fstack-protector-strong`) active (`__stack_chk_guard` checks visible in the disassembly).

## 6. Recommendations before production

1. Independent third-party review of `kdbx_read.c`, `vault_store.c`, `session.c`, `scr_usb.c`, `platform_security.c`.
2. Execute TEST_PLAN H-SEC on production-configured units (flash dump, JTAG, download mode, rollback).
3. Implement F-11 (TinyUSB CDC, disable USB-Serial-JTAG).
4. Evaluate the Rev C secure element for the failure counter and wrap secret (F-13).
5. Continuous fuzzing (libFuzzer targets for `cp_kdbx_read_header/body`, `cp_xfer_parse_byte`, `cp_vardict_parse_kdf`).
