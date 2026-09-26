# CryptPass — Firmware & Software Architecture

Phase 3 deliverable. The implementation follows this document; section
numbers are referenced from code comments.

## 1. Principles

1. **Portable core, thin platform.** All security-relevant logic (crypto
   glue, KDBX, vault model, storage commit protocol, lock policy, password
   generator, UI state machine, USB protocol) lives in the platform-independent
   component `firmware/components/cryptpass_core` (C11). It builds unchanged
   for ESP32-S3 (ESP-IDF component) and for Linux/macOS (host tests +
   simulator). Hardware drivers live in `firmware/main/`.
2. **One owner for the vault.** Only the UI task touches the decrypted vault.
   Long operations (KDF, save, import, export) run on a worker task while the
   UI is in a BUSY state that forbids vault access → no locking needed around
   the data model, no data races.
3. **No secret leaves the core through logs.** The core has no logging of
   variable data at all; the platform log macros are never passed secret
   buffers (audited, SECURITY_AUDIT.md).
4. **Few tasks.** Five FreeRTOS tasks (below). No task per screen, no task per
   peripheral.

## 2. Repository layout

```
CryptPass/
├── README.md
├── docs/                       all design, security, manufacturing documents
├── firmware/                   ESP-IDF project (idf.py build)
│   ├── CMakeLists.txt
│   ├── partitions.csv
│   ├── sdkconfig.defaults              development defaults
│   ├── sdkconfig.defaults.production   hardening overlay (secure boot, FE, …)
│   ├── main/                   ESP32-S3 platform layer
│   │   ├── app_main.c          boot sequence, task creation
│   │   ├── board/              pin map, I2C bus
│   │   ├── display/            ST7796S SPI driver + backlight
│   │   ├── input/              TCA8418 driver, power button, input task
│   │   ├── battery/            MAX17048 driver
│   │   ├── power/              BQ25895 driver, USB-C CC detection, power task
│   │   ├── thermal/            temperature sources → core thermal policy
│   │   ├── storage/            vault partition block device, NVS key-value store
│   │   ├── security/           entropy harvest, HMAC device key, eFuse status
│   │   ├── usb/                USB-Serial-JTAG transport, OTA sink
│   │   └── settings/           (NVS-backed settings live in storage/kv_nvs.c)
│   └── components/
│       ├── cryptpass_core/     portable core (see §3)
│       ├── argon2/             PHC Argon2 reference implementation (vendored, CC0/Apache-2.0)
│       ├── yxml/               yxml streaming XML tokenizer (vendored, MIT)
│       └── miniz/              miniz (host builds only; ESP32-S3 uses ROM miniz)
├── tests/                      host test-suite (CMake/CTest) + KDBX interop tests (Python)
├── tools/
│   ├── simulator/              host platform layer: framebuffer→PNG, scripted keys
│   ├── cryptpass_cli.py        host side of the USB transfer protocol
│   ├── fontgen.py              bitmap font generator
│   └── *.sh                    build/test helpers
├── hardware/                   netlist, BOM CSV, PCB notes
└── enclosure/                  OpenSCAD sources, STL, drawings
```

## 3. Core component modules

| Module | Files | Responsibility |
|---|---|---|
| util | `secmem.c`, `arena.c`, `b64.c`, `str.c` | zeroisation, constant-time compare, stack burn, secure internal-RAM allocations, PSRAM arena, base64, UTF-8-safe string helpers |
| crypto | `crypto.c`, `kdf.c`, `rng.c` | thin wrappers over mbedTLS (SHA-256/512, HMAC, AES-CBC, ChaCha20, AES-GCM, HKDF), Argon2 & AES-KDF, CTR-DRBG |
| kdbx | `kdbx_hdr.c`, `kdbx_read.c`, `kdbx_write.c`, `vardict.c`, `gz.c` | KDBX 4 header, HMAC block stream, payload cipher, gzip, inner header, XML SAX → model, model → XML |
| db | `db.c`, `db_search.c` | in-RAM vault model, protected strings, CRUD, groups, favorites, search, sorting |
| storage | `vault_store.c` | A/B slot commit protocol, device-bound wrap layer, verification |
| security | `lockpolicy.c`, `quickunlock.c`, `session.c` | failure counter & delays, PIN quick-unlock, unlock/lock orchestration |
| gen | `pwgen.c`, `strength.c` | password generator, strength estimator |
| xfer | `xfer.c` | USB transfer protocol (framing, CRC, state machine) |
| thermal/power policy | `policy.c` | battery/thermal thresholds with hysteresis |
| ui | `gfx.c`, `font_*.c`, `widgets.c`, `ui.c`, `scr_*.c` | renderer, widgets, screen state machine |
| platform API | `include/cp/platform.h` | everything the core needs from the outside world |

## 4. Tasks (ESP32-S3)

| Task | Core | Prio | Stack | Role |
|---|---|---|---|---|
| `ui` | 0 | 5 | 16 KB (internal RAM) | Event loop: `cp_ui_handle_event()`. Owns the vault model and UI state. Renders into the PSRAM frame buffer and flushes dirty rectangles. |
| `input` | 0 | 6 | 3 KB | Waits on TCA8418 INT / power-button ISR notifications, reads the key FIFO over I²C, applies auto-repeat, posts `EV_KEY` to the UI queue. |
| `worker` | 1 | 4 | 24 KB (internal RAM) | Executes jobs submitted by the UI: KDF, vault open/save/verify, import/export streaming, OTA writes. Burns (zeroes) its stack after every job. |
| `power` | 0 | 3 | 4 KB | Every 5 s (and on CHG/FG interrupts): reads BQ25895 + MAX17048 + temperatures, applies charge policy, feeds the watchdog of the charger, posts `EV_POWER`. |
| `usb` | 0 | 4 | 4 KB | Reads the USB-Serial-JTAG CDC channel. When USB mode is off, drains and drops input. When on, feeds bytes to the xfer protocol (which posts requests to the UI for confirmation). |

Inter-task communication: one FreeRTOS queue into the UI task (`cp_event_t`,
32 entries); one queue into the worker (job descriptors). No shared mutable
state other than those queues and the (read-only-while-busy) vault.

The host simulator runs the same core event loop in a single thread and
executes jobs synchronously.

## 5. Unlock / lock data flow

```
 keypad ─► ui: master password buffer (secure, internal RAM, max 128 B)
            │ job: UNLOCK
            ▼
 worker: lockpolicy_begin_attempt()  (fail_count++ persisted BEFORE KDF)
         read slot header → KDF params
         composite = SHA256(SHA256(password))           [KDBX composite key]
         wipe(password buffer)
         T = Argon2/AES-KDF(composite, params)          [transformed key]
         W = HKDF(HMAC_eFuse("CPWRAP1"‖salt‖T))  or HKDF(T) if unprovisioned
         AES-256-GCM decrypt slot (streaming) ─► KDBX reader
             header HMAC check (key from T + master seed)
             HMAC block stream verify ─► AES/ChaCha20 decrypt ─► gunzip ─► inner header ─► yxml SAX
             SAX builds vault model in PSRAM arena; protected values are
             re-encrypted immediately under a fresh per-session ChaCha20 key
         GCM tag verified at end; any failure → discard whole model
         success → lockpolicy_success() (fail_count = 0)
 ui:     session holds T (secure buffer) for later saves; status LED on
```

Lock (key, timeout, power button, sleep, thermal, low battery):
wipe the model arena, session key, T, clipboard, search strings, edit
buffers, frame buffer; status LED off; display lock screen.

## 6. Storage and power-fail safety

### 6.1 Flash layout (16 MB, `firmware/partitions.csv`)

| Partition | Offset | Size | Notes |
|---|---|---|---|
| bootloader | 0x0 | ≤ 0xF000 | secure-boot-signed in production |
| partition table | 0x10000 | 0x1000 | offset moved to 0x10000 to leave room for the secure-boot bootloader |
| nvs | 0x11000 | 24 KB | settings, lockout counter (NVS encryption in production) |
| otadata | 0x17000 | 8 KB | OTA selection |
| phy_init | 0x19000 | 4 KB | unused while radios are off |
| ota_0 / ota_1 | 0x20000 / 0x320000 | 3 MB each | A/B firmware |
| vault | 0x620000 | 4 MB | two 2 MB slots, `encrypted` flag |
| staging | 0xA20000 | 5.875 MB | import staging area (`encrypted`); erased after each import |

### 6.2 Vault slot format

```
offset 0x0000  slot header (little-endian, 256 bytes used of a 4 KB sector)
   magic "CPVAULT1" | version u16 | flags u16 | generation u64
   binding u8 (0 = none, 1 = HMAC eFuse) | kdf_type u8 | reserved u16
   kdf: argon2 version u32 | memory u64 | iterations u64 | parallelism u32 | aes_rounds u64 | salt[32]
   wrap_salt[32] | gcm_iv[12] | payload_len u32 | payload_sha256[32] | gcm_tag[16]
   header_crc32 u32
offset 0x1000  payload = AES-256-GCM(W, iv, aad = header bytes up to gcm_iv) of the KDBX 4 file
```

### 6.3 Commit protocol

1. Select the slot that is **not** the current valid one (or the invalid/lower-generation one).
2. Erase the slot (header sector first → slot is invalid for the whole write).
3. Stream: model → XML → gzip → KDBX encrypt/HMAC → GCM → flash, computing SHA-256 of what is written.
4. **Read back** the payload; recompute SHA-256; compare.
5. **Full verify:** re-open the new slot in verify-only mode (GCM tag, KDBX header HMAC, all block HMACs, XML well-formed) using the in-session T.
6. Write the header with `generation = current + 1` and CRC-32 (the **commit point**).
7. Read back and validate the header.

Power loss before step 6 → the new slot has no valid header → the previous
slot is used. Power loss during step 6 → CRC mismatch → previous slot used.
After step 7 both slots are valid and the higher generation wins; the older
one remains as "previous version" (restorable from the Database menu).

At open: both headers are read; candidates sorted by generation; a slot is
accepted only if header CRC, payload SHA-256 and (after unlock) GCM + KDBX
checks pass; otherwise the next candidate is tried and the UI reports
"Recovered previous version".

## 7. Memory budget (ESP32-S3-WROOM-1-N16R8)

| Region | Use | Size |
|---|---|---|
| Internal SRAM (≈ 512 KB, ~ 320 KB free for app) | task stacks (≈ 51 KB), secure buffers (keys, password input, decrypted field view: 4 KB pool), mbedTLS contexts, I/O buffers (block 16 KB), yxml stack (1 KB) | ≈ 120 KB |
| PSRAM 8 MB | frame buffer 480×320×2 = 300 KB | 0.3 MB |
| | Argon2 working memory (only during KDF, freed + wiped after) | up to 6 MiB |
| | vault arena (strings + records) — typically 150–400 KB for 1,000 entries; hard cap 1.5 MB | ≤ 1.5 MB |
| | gzip inflate dictionary 32 KB + deflate state ≈ 160 KB (only during open/save) | 0.2 MB |

The KDBX file is never held in RAM as a whole: it is streamed in 16 KB
blocks (flash → GCM → HMAC-block → cipher → inflate → XML tokenizer).
Only the parsed, compact model lives in PSRAM. A true page-based on-demand
model is not possible with KDBX (whole-payload CBC/ChaCha20 stream +
compression), which is why the design stores protected fields encrypted in RAM
instead.

Limits (enforced, errors are reported, never truncated silently): 4,000
entries, 500 groups, 64 KB per field value, 32 custom fields per entry,
arena ≤ 1.5 MB.

## 8. UI architecture

- Custom renderer on an RGB565 frame buffer (no LVGL): we control every
  copy of secret text. Secret strings are rendered straight from a secure
  buffer into pixels and the buffer is wiped; the only other trace is pixels,
  which are cleared on lock.
- Two monospace anti-aliased bitmap fonts generated from DejaVu Sans Mono
  (`tools/fontgen.py`): 8×16 (body), 12×24 (titles, password view).
  Coverage: ASCII + Latin-1 + a few symbols (•, …, arrows).
- Screen stack (max depth 8). Each screen implements
  `enter / leave / event / render`. Generic widgets: list (virtualised,
  handles thousands of rows), text field (with cursor, masked mode),
  multi-line text area, form, dialog, toast, progress.
- Dirty-rectangle flushing: each render marks changed regions; the platform
  flushes them over SPI DMA.

See [UI_DESIGN.md](UI_DESIGN.md).

## 9. USB transfer protocol (summary)

Frames over the CDC byte stream:

```
 'C' 'P' | type u8 | seq u8 | len u16 LE | payload[len ≤ 4096] | crc32 u32 LE (over type..payload)
```

Commands: `HELLO`, `EXPORT_BEGIN`, `EXPORT_CHUNK` (device→host), `IMPORT_BEGIN`,
`IMPORT_CHUNK`, `IMPORT_END`, `FW_BEGIN`, `FW_CHUNK`, `FW_END`, `ABORT`,
`STATUS`. Every *_BEGIN requires the device to be unlocked, in USB mode, and
an on-device confirmation; otherwise the device answers `DENIED`. Details in
SECURITY.md §7 and `components/cryptpass_core/src/xfer/xfer.c`.

## 10. Build configurations

| Config | Where | Purpose |
|---|---|---|
| Host debug + ASan/UBSan | `tests/` CMake | unit + interop tests, fuzz smoke tests |
| Simulator | `tools/simulator` (built by the same CMake) | scripted UI runs → PNG screenshots |
| ESP32-S3 development | `firmware/sdkconfig.defaults` | prototype (no eFuse burning) |
| ESP32-S3 production | `sdkconfig.defaults` + `sdkconfig.defaults.production` | secure boot, flash encryption, JTAG off, console off, anti-rollback |
