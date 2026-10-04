# CryptPass — Test Plan

Status legend: **AUTOMATED** (runs in `tools/run_all_tests.sh` / CI),
**MANUAL**, **REQUIRES HARDWARE** (P0/P1 units needed; procedure defined,
not yet executed).

## 1. Automated host tests (simulator platform, ASan + UBSan)

Run: `tools/run_all_tests.sh` (or `ctest` in `build/host`). Current result:
**5/5 C suites + pykeepass interop + KeePassXC interop pass** (see §6).

| Area | Test | Suite / function | Status |
|---|---|---|---|
| **Crypto** | SHA-256/512 KAT, HMAC (RFC 4231), HKDF (RFC 5869), ChaCha20 (RFC 7539) | `test_crypto: t_sha, t_hmac_hkdf, t_chacha` | AUTOMATED |
| | AES-CBC/ChaCha20 streaming, odd chunking, padding | `t_cipher_stream` | AUTOMATED |
| | GCM round-trip, tag forgery rejected | `t_gcm` | AUTOMATED |
| | KDF determinism, sensitivity, memory cap, version check | `t_argon2` | AUTOMATED |
| | Argon2d/Argon2id/AES-KDF compatibility | interop (pykeepass, KeePassXC) | AUTOMATED |
| | Encryption / decryption | `test_store`, interop | AUTOMATED |
| | Wrong password | `t_create_open`, interop wrong-password | AUTOMATED |
| | Corrupted database | `t_corruption_fallback`, interop corruption, `t_kdbx_fuzz` (3,000 mutated files) | AUTOMATED |
| | Password generation (all lengths 8–64, classes, look-alikes, uniformity) | `t_pwgen`, `t_rng` | AUTOMATED |
| | Strength estimator sanity | `t_strength` | AUTOMATED |
| | Secure buffers, constant-time compare, CRC | `t_secmem` | AUTOMATED |
| **Database** | Create / read / update / delete | `test_db: t_crud_search`, `test_ui` | AUTOMATED |
| | Search (case-insensitive, title/user/URL/tags) | `t_crud_search`, `t_entries_search_clipboard` | AUTOMATED |
| | Groups (nesting, depth limit, delete rules) | `t_groups` | AUTOMATED |
| | Favorites (tag round-trip) | `t_crud_search`, interop | AUTOMATED |
| | Limits (4,000 entries), compaction | `t_limits_compact` | AUTOMATED |
| | Import / export | `t_export_import`, `t_usb_export_import` | AUTOMATED |
| | KDBX interop both directions (5 variants, history/attachment reporting, P=2) | `tests/interop/test_interop.py` | AUTOMATED |
| | KeePassXC 2.7 reads/writes our files; KDBX3 rejected with hint | `tests/interop/test_keepassxc.sh` | AUTOMATED |
| **UI** | Navigation, setup rules (length/strength/mismatch) | `test_ui: t_setup_rules` | AUTOMATED |
| | Keyboard map (sticky/caps SHIFT, FN layer, special keys) | `t_keymap` | AUTOMATED |
| | Locking (key, power button), LED, wipe on lock | `t_lock_unlock` | AUTOMATED |
| | Timeouts: dim 30 s, auto-lock 5 min/30 s, deep sleep, reveal 15 s, clipboard 30 s, settings persistence | `t_autolock_and_timers`, `t_entries_search_clipboard` | AUTOMATED |
| **Hardware abstraction** | Display (frame buffer, band-diff flush) | simulator screenshots, `docs/images/ui` | AUTOMATED (MOCKED) |
| | Keypad | `t_keymap` (keymap), input task | MOCKED / REQUIRES HARDWARE |
| | Battery / power policy (low, critical, shutdown, thermal hysteresis) | `t_policy`, `t_power_policy` | AUTOMATED (MOCKED) |
| | USB protocol (framing, CRC, fuzz, flows, denial, busy) | `t_xfer`, `t_usb_*` | AUTOMATED (MOCKED) |
| | Temperature | `t_policy` thresholds | MOCKED |
| **Reliability** | Power loss during write — each commit step | `t_power_loss_steps` | AUTOMATED |
| | Power loss at random byte offsets / during erase (200 trials) | `t_power_loss_random` | AUTOMATED |
| | Sudden reset (RTC loss → PIN gone, counter kept) | `t_quickunlock`, `t_lockpolicy` | AUTOMATED |
| | Low battery / full battery policy | `t_policy` | AUTOMATED |
| | Database corruption → previous version | `t_corruption_fallback` | AUTOMATED |
| | Repeated lock/unlock | `test_ui` (dozens of cycles across tests) | AUTOMATED |
| | Long-running operation (1,500-entry vault, compaction) | `t_limits_compact` | AUTOMATED |
| | Brute-force delays incl. reboot | `t_lockpolicy` | AUTOMATED |
| | Device binding (vault unreadable without the eFuse key) | `t_binding` | AUTOMATED (MOCKED HMAC) |
| **Firmware** | ESP-IDF v5.5.5 build, dev + production configs | `tools/build_firmware.sh`, CI | AUTOMATED |
| **Mechanical** | Interference check (components incl. swollen battery vs printed parts) | `tools/enclosure_check.py` | AUTOMATED |

## 2. Hardware tests (REQUIRES HARDWARE)

### H-BRINGUP (P0 bench)
1. Flash dev firmware; boot log shows `security: sb=0 fe=off …` and no errors.
2. Display shows boot screen; measure full-frame flush time (target < 35 ms at 80 MHz).
3. Keypad: every key produces the expected event (`cp_keymap_label`); chord and sticky modifiers; auto-repeat.
4. I²C devices at 0x34 / 0x36 / (0x6A on P1).

### H-KDF
1. Create vault with default target 1500 ms; record Argon2 iterations and actual unlock time (goal ≤ 3 s, PRD U-03).
2. Repeat at 240 MHz and with PSRAM at 80 MHz; record variance.

### H-PWR (POWER_DESIGN verification)
| Measurement | Condition | Pass |
|---|---|---|
| Screen-on current | 50 % backlight, idle UI | ≤ 90 mA @ 3.7 V |
| Deep-sleep current | locked, display off | ≤ 200 µA |
| Ship-mode current | power off | ≤ 50 µA |
| Charge current | USB-C 3 A source | 1.7–1.9 A |
| Charge time | 5 % → 100 % | ≤ 3.5 h |
| Runtime | continuous screen-on loop, 50 % | ≥ 45 h |
| Low-battery | discharge to 3 % | lock + ship mode, no brown-out resets |

### H-THERM
1. Charge at 1.8 A with screen on, 35 °C ambient, 3 h: charger case ≤ 70 °C, battery ≤ 45 °C, shell ≤ 45 °C.
2. NTC fault simulation (TS open/short): charging stops; UI warning.

### H-PWRFAIL
1. 200 random battery disconnects during saves (relay-controlled) → vault always opens (last committed or previous version).
2. Brown-out during firmware update → previous firmware boots.

### H-SEC (production-configured unit)
1. `esptool.py read_flash` → refused (secure download mode).
2. JTAG connection → no TAP detected.
3. Flash an unsigned app via ROM → does not boot (secure boot).
4. Flash an older signed app (lower secure_version) → refused (anti-rollback).
5. Desolder/dump SPI flash → ciphertext; no KDBX signature found (`03d9a29a`).
6. USB fuzzing (random frames, 1 h) with device in USB mode → no crash, no state change without confirmation.
7. USB mode off: send frames → no response.
8. Verify no secrets on UART0 during all operations (production: console disabled).

### H-MECH
1. Fit check with real parts (display panel, battery, PCB) — no forced fits; battery pocket clearance ≥ 0.8 mm.
2. Drop: 1.0 m (P1) / 1.2 m (production), 6 faces + 4 corners; device boots, no cracks at bosses.
3. Key life: 100,000 presses on 5 keys (fixture); TPU web fatigue inspection.
4. Button feel: actuation 1.4–1.9 N.

## 3. Security regression tests (automated, run on every commit)

- Source grep audit (SECURITY_AUDIT.md §3): no `rand(`, no `printf`/`ESP_LOG` of buffers named `pw|pass|key|secret|T`.
- ASan/UBSan clean test run; leak check: `cp_secure_live_allocations()` returns to baseline after lock.

## 4. Exit criteria for P1 → P2

All automated tests pass; H-BRINGUP, H-KDF, H-PWR, H-PWRFAIL, H-MECH pass on
≥ 3 units; H-SEC passes on ≥ 1 production-configured unit.

## 5. Traceability

Every PRD requirement ID maps to at least one test above (functional: §1
Database/UI rows; security: SECURITY.md §§3–7 ↔ §1 Crypto/Reliability and §2
H-SEC; power/thermal: §2 H-PWR/H-THERM).

## 6. Latest run (host)

```
test_crypto   11 groups, 62,444 checks, 0 failures
test_db        4 groups,     68 checks, 0 failures
test_store    10 groups,    646 checks, 0 failures   (200 random power cuts: 66 kept previous, 134 committed)
test_misc      3 groups,     27 checks, 0 failures   (2 M-byte USB fuzz, 3,000 mutated KDBX files)
test_ui        8 groups,    399 checks, 0 failures
interop (pykeepass 4.x)            PASS
interop (KeePassXC 2.7.6)          PASS
```

## 7. Raspberry Pi bare-metal edition

| Test | Where | What it proves |
|---|---|---|
| `test_rpi_input` (host, ASan/UBSan) | `tests/unit/test_rpi_input.c` | serial-terminal decoding (arrows, F-keys, lone ESC timing, control keys, UTF-8) and the TCA8418 keypad path (init registers, chorded/sticky SHIFT, OK, key repeat) against a simulated controller |
| `rpi_sdcard.py --selftest` | `tools/rpi_sdcard.py` | the generated FAT32 boot partition reads back with pyfatfs (independent implementation) |
| `rpi_e2e.py` (QEMU `raspi2b`) | `tools/rpi_e2e.py` | real kernel7 image: first boot + data-partition format, frame buffer pixel-identical to the simulator, vault create/lock/wrong password/unlock, KV persistence, two power cycles, export → pykeepass, KeePass Argon2d 64 MiB import, boot partition untouched |
| Hardware bring-up (REQUIRES HARDWARE) | [RASPBERRY_PI §7](RASPBERRY_PI.md) | SD timing on real cards, HDMI/DSI output, PL011 baud on real clocks, TCA8418 keypad, MAX1704x gauge, Argon2 timing with caches |

Latest run: `test_rpi_input` 57 checks, 0 failures; `rpi_sdcard.py --selftest` OK; `rpi_e2e.py` **27/27**
(arm-none-eabi-gcc 13.2.1, QEMU 8.2.2).
