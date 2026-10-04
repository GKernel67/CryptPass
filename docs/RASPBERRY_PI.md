# CryptPass — Raspberry Pi bare-metal edition

CryptPass also runs as its own small "operating system" on a Raspberry Pi. No
Linux is involved: the GPU firmware loads `kernel7.img` straight from the SD
card. That kernel brings up the hardware, then runs the **same portable
CryptPass core** as the ESP32-S3 handheld:

- KDBX 4 (KeePass format)
- A/B vault slots
- lockout policy
- password generator
- the complete UI
- transfer protocol

Source: `rpi/` (≈ 2,400 lines of C and assembly). The core in
`firmware/components/cryptpass_core` is unchanged apart from three build-time
limits that the Pi raises.

![welcome](images/rpi/rpi_01_welcome.png) ![entry](images/rpi/rpi_04_entry.png)

*Screenshots taken from the Pi kernel's frame buffer under QEMU by
`tools/rpi_e2e.py`.*

## 1. Supported hardware

| | Supported | Notes |
|---|---|---|
| Boards | **Raspberry Pi 2B (v1.1), 3B, 3B+, Zero 2 W, CM3** | BCM2836/BCM2837, 32-bit mode (`kernel7.img`) |
| Not supported | Pi 1 / Zero / Zero W (ARMv6), Pi 4 / 400 / CM4, Pi 5 | other peripheral base/controllers; see §9 |
| Display | anything the Pi drives through the GPU: HDMI monitors, **3.5"/5"/7" HDMI panels**, the official **7" DSI** display | The GPU scales the 480×320 UI to the panel. SPI "GPIO" LCDs (ILI9486 etc.) are **not** supported. |
| Keyboard | **serial terminal** on the PL011 UART, and/or the **CryptPass 55-key keypad** (TCA8418 on I²C) | USB keyboards are not supported (no USB host stack, §9) |
| Storage | the SD card: FAT32 boot partition + a raw data partition (type `0xDA`) | |
| Battery (optional) | MAX17048/MAX17043-class fuel gauge at I²C 0x36 (several UPS HATs) | without one, the battery icon is hidden |

## 2. Architecture

```
GPU firmware (bootcode.bin, start.elf) ── loads kernel7.img at 0x8000, core 0
   boot.S   HYP→SVC, park cores 1-3, stacks, VFP/NEON on, .bss cleared, vectors
   main.c   MMU+caches → UART → heap limit (mailbox) → RNG → frame buffer → SD/storage
            → I²C keypad/gauge → cp_ui_init() → event loop
   event loop (single core, polled, no interrupts):
        UART bytes ─► ANSI decoder ─┐
        TCA8418 FIFO ─► keymap ─────┼─► key events ─► cp_ui_handle_event()
        250 ms tick, 5 s power poll ┘          │ submits a job (KDF/save/import/export)
                                               ▼
        job runs once the UI has drawn its busy screen → CP_EV_JOB_DONE
        "USB transfer mode" → the UART carries CryptPass transfer frames
```

The jobs keep the same contract as the ESP32 worker task: a job runs while the
UI shows its busy state, and its result arrives as an event. On the Pi the job
runs on the UI's core right after that screen is drawn. Long AES-KDF loops
drain the UART into a 4 KiB ring buffer (`cp_plat_yield`), so keys typed
during a KDF are not lost.

| Platform function (`cp/platform.h`) | Raspberry Pi implementation | Status |
|---|---|---|
| time | BCM2835 system timer (1 MHz); wall clock only once set (HELLO from the host tool or *Settings → Clock*) | IMPLEMENTED |
| memory | newlib `malloc`; the heap runs up to the ARM memory limit reported by the firmware (960 MiB on a 1 GB Pi with `gpu_mem=64`) | IMPLEMENTED |
| entropy | BCM283x hardware RNG → mbedTLS CTR-DRBG, mixed with key-timing jitter (core) | IMPLEMENTED |
| device-bound key (`cp_plat_device_hmac`) | **none**: the BCM283x has no write-only key storage | NOT AVAILABLE (by design, §8) |
| settings (KV) | two CRC-protected copies on the SD data partition, written alternately | IMPLEMENTED |
| vault / staging block devices | SD data partition; emulates the NOR contract (16-byte writes, 4 KiB erase to 0xFF) | IMPLEMENTED |
| display | VideoCore mailbox frame buffer, 480×320 RGB565; the core's dirty-band flush copies into it | IMPLEMENTED |
| backlight | HDMI has no software backlight: settings < 50 % and idle dimming darken the pixels; screen off = black + `blank` tag | PARTIAL |
| beep | no buzzer | NOT IMPLEMENTED |
| status LED | optional GPIO (`-DRPI_STATUS_LED_GPIO=26`) | IMPLEMENTED, REQUIRES HARDWARE |
| power info | SoC temperature (mailbox); battery from an optional MAX1704x gauge | IMPLEMENTED; gauge REQUIRES HARDWARE |
| ship mode / power off | screen wiped, firmware halt (watchdog → partition 63); unplug | IMPLEMENTED |
| deep sleep | the screen stays dark; the next key wakes it (the vault is already locked and wiped) | PARTIAL (no low-power state) |
| reboot | PM watchdog | IMPLEMENTED |
| transfer link ("USB transfer mode") | the same framed protocol on the serial console (`tools/cryptpass_cli.py -p /dev/ttyUSB0`) | IMPLEMENTED |
| firmware update (OTA) | refused: the Pi 2/3 boot ROM cannot verify signatures; update = replace `kernel7.img` on the SD card | NOT OFFERED (by design) |
| security info | board/SoC name from the firmware; secure boot / flash encryption reported as **off** | IMPLEMENTED |

## 3. Storage layout

The SD card has two partitions: partition 1 is the FAT32 boot partition,
and partition 2 (MBR type `0xDA`) holds the CryptPass data. CryptPass
**never writes outside partition 2**, and the e2e test checks this.

| Offset in partition 2 | Size | Content |
|---|---|---|
| 0 | 512 B | superblock `CPRPIDAT`, layout version, CRC |
| 64 KiB / 128 KiB | 2 × 64 KiB | settings + failure counter, copies A/B (sequence number + CRC-32; the older copy survives a torn write) |
| 1 MiB | 16 MiB | vault: two A/B slots (`cp_vault_store`, power-safe commit) |
| 17 MiB | 16 MiB | import staging area |

The minimum partition size is 33 MiB. A blank partition is formatted on first
boot. The vault slot format is the same as on the ESP32: the wrap is in
**unbound** mode (HKDF of the KDBX transformed key), and the payload is the
KDBX 4 file. A finished SD write command (busy line released) is durable.

## 4. Build

Toolchain: `arm-none-eabi-gcc` (13.2 tested) with newlib, and CMake ≥ 3.16.
Ubuntu/Debian: `sudo apt install gcc-arm-none-eabi libnewlib-arm-none-eabi cmake`.

```bash
cmake -S rpi -B build/rpi          # the toolchain file is selected automatically
cmake --build build/rpi -j         # -> build/rpi/kernel7.img (≈ 290 KB) + kernel7.elf
```

mbedTLS 3.6 sources are taken from `CP_MBEDTLS_DIR`, `$IDF_PATH`, an existing
host build (`build/host/_deps`), or fetched (v3.6.4).

Build options:

| CMake option | Default | Meaning |
|---|---|---|
| `RPI_KDF_TARGET_MS` | 1500 | Argon2 calibration target for new vaults |
| `RPI_STATUS_LED_GPIO` | -1 | GPIO for an "unlocked" LED |

Limits compiled into the Pi build:

| Limit | Pi | ESP32 |
|---|---|---|
| Argon2 memory, new vaults | 32 MiB | 4 MiB |
| Largest openable KDF | 256 MiB (KeePass/KeePassXC defaults open fine) | 6 MiB |
| Vault arena | 8 MiB | 1.5 MiB |

## 5. Make an SD card

```bash
python3 tools/rpi_sdcard.py --download-firmware -o cryptpass-rpi.img   # or --firmware DIR
sudo dd if=cryptpass-rpi.img of=/dev/sdX bs=4M conv=fsync               # or Raspberry Pi Imager → "Use custom"
```

The 128 MiB image contains:

- **p1 FAT32:** `bootcode.bin`, `start.elf` and `fixup.dat`, Broadcom's GPU
  firmware from [raspberrypi/firmware](https://github.com/raspberrypi/firmware/tree/master/boot),
  which is redistributable but not stored in this repository. Also
  [`rpi/boot/config.txt`](../rpi/boot/config.txt) and `kernel7.img`.
- **p2:** the empty CryptPass data partition.

Using an existing card instead: copy those five files to its FAT partition and
add a primary partition of type `da` of at least 33 MiB (for example with
`fdisk`: `n`, then `t` = `da`).

To update, replace `kernel7.img` on the boot partition. The vault in p2 is kept.

## 6. Use

**Serial console** — required at first use if there is no keypad. Connect a
3.3 V USB-UART adapter:

| Pi header pin | Signal | Adapter pin |
|---|---|---|
| 6 | GND | GND |
| 8 | GPIO14, TXD | RX |
| 10 | GPIO15, RXD | TX |

Then run `picocom -b 115200 /dev/ttyUSB0` or `screen /dev/ttyUSB0 115200`.
The console prints boot messages and `[ui] screen=<name>` lines; it never
prints field contents.

| Terminal key | CryptPass key | Terminal key | CryptPass key |
|---|---|---|---|
| arrows, PgUp/PgDn, Home/End | navigation | Enter | ENTER |
| Tab | OK | Esc | ESC |
| Backspace | DEL | Delete / Ctrl-U | CLEAR |
| F1 / Ctrl-E | MENU | F2 / Ctrl-K | SYM |
| F3 / Ctrl-L | LOCK | F4 / Ctrl-P | POWER (short press) |
| F5 / Ctrl-X | POWER held (power menu) | printable / UTF-8 text | characters |

**CryptPass keypad** (optional): the 55-key matrix from
[HARDWARE §4](HARDWARE.md) on a TCA8418, at I²C address 0x34 and 3.3 V. Wire
it as follows:

| TCA8418 | Pi header pin |
|---|---|
| VCC | 1 (3V3) |
| SDA | 3 (GPIO2) |
| SCL | 5 (GPIO3) |
| GND | 9 |
| RESET | 3V3 |

The INT line is not needed because the Pi polls the keypad every 10 ms. It
uses the same keymap as the handheld, with chorded or sticky SHIFT/FN and key
repeat.

**Backup / restore:** select *USB transfer mode* on the device. On the
computer, run `python3 tools/cryptpass_cli.py -p /dev/ttyUSB0 export
backup.kdbx` (or `import`) and confirm on the device. In this mode the console
log pauses. Terminal keys still work, except `C`, which may start a frame.

## 7. Testing (QEMU)

QEMU's `raspi2b` machine (BCM2836) has the same peripheral map as the Pi 3,
and the kernel runs on it unmodified:

```bash
python3 tools/rpi_sdcard.py --download-firmware -o sd.img  # 128 MiB: QEMU needs a power-of-two size
qemu-system-arm -M raspi2b -kernel build/rpi/kernel7.elf \
    -drive file=sd.img,if=sd,format=raw -serial stdio      # QEMU loads the ELF itself (no GPU firmware)
python3 tools/rpi_e2e.py                                   # automated end-to-end test
```

`tools/rpi_e2e.py` boots the real kernel in QEMU on an image made by
`rpi_sdcard.py`. No layer of the Pi platform is mocked: QEMU emulates the
SoC. The test drives the UI over the serial port and checks:

| # | What is checked | Result |
|---|---|---|
| 1 | First boot formats the data partition. The mailbox frame buffer comes up. The welcome screen is **pixel-identical** to the host simulator below the status bar. | pass |
| 2 | Create a vault (Argon2, 32 MiB, ≈ 1.4 s in QEMU). Add an entry. Lock. A wrong password is rejected. Unlock. The failure counter is persisted in the KV store with a valid CRC. | pass |
| 3 | After a power cycle (new QEMU process, same SD image), the partition is mounted without a re-format, and the vault and entry are still there. | pass |
| 4 | The transfer link works: HELLO, an export confirmed on the device, a SHA-256 check, and **pykeepass opens the export** (KDBX 4, GitHub/octocat, generated password). | pass |
| 5 | A KeePass-style file (pykeepass, **Argon2d 64 MiB**, groups) is imported over the link, unlocked on the device and confirmed. | pass |
| 6 | After a power cycle, the imported vault unlocks with its own password and its entries are found. The FAT boot partition is unchanged. | pass |

Result: **27/27 checks**. Host unit test `test_rpi_input` covers the terminal
decoder and the keypad path against a simulated TCA8418. `rpi_sdcard.py
--selftest` reads the generated FAT32 partition back with pyfatfs.

**Not verifiable in QEMU, so REQUIRES HARDWARE:**

- SD timing on real cards (the driver follows the SDHCI spec and BCM2835
  quirks: 32-bit accesses, paced register writes at 400 kHz)
- real HDMI/DSI output
- the TCA8418 keypad and MAX1704x gauge
- the PL011 baud divisor on real clocks
- Argon2 speed with caches. The MMU and caches are enabled, and calibration
  adapts the iteration count.

## 8. Security: what changes compared with the ESP32-S3 device

The Pi is a **convenient, inspectable** CryptPass, not a hardened one. Use a
long passphrase (≥ 5 random words). On the Pi, the passphrase and Argon2 are
the whole protection.

| Property | ESP32-S3 handheld | Raspberry Pi edition |
|---|---|---|
| Vault binding to the device | eFuse HMAC key (read-protected): a flash dump alone is useless | **none**: anyone with the SD card can attack the passphrase offline |
| Failure counter / lockout delays | on encrypted flash | on the SD card: an attacker can reset it by rewriting the card. It only stops on-device guessing. |
| Argon2 for new vaults | 4 MiB | **32 MiB**: stronger per guess against GPU attacks |
| Secure boot / signed updates | Secure Boot V2, anti-rollback | **none**: the Pi 2/3 boot ROM loads any `kernel7.img`. Guard the card, and verify the image hash you build. |
| Debug access | JTAG disabled by eFuse | JTAG pins are not muxed by CryptPass. The serial console shows only screen names. |
| RAM after lock | wiped by the core | wiped by the core; no swap, no other software, RAM is lost at power-off |
| Radios | not in the build | not used: Wi-Fi/BT are never initialised (no drivers) |

Recommended use: keep the card in the Pi, keep exported backups encrypted
(they are KDBX files), and treat physical access to the SD card the way you
would treat access to a `.kdbx` file.

## 9. Limitations and next steps

| Item | Status |
|---|---|
| USB keyboard (needs a DWC2 USB host stack + LAN951x hub driver) | NOT IMPLEMENTED |
| 3.5" SPI GPIO LCDs (ILI9486) and resistive touch (XPT2046) | NOT IMPLEMENTED — use an HDMI panel |
| Pi 4 / 400 / CM4 (BCM2711: base 0xFE000000, EMMC2, RNG200, GIC) and Pi 5 (RP1) | NOT IMPLEMENTED (`RPI_PERIPH_BASE` is configurable, the drivers differ) |
| Second-core worker (UI animation during KDF) | NOT IMPLEMENTED — jobs run synchronously, with a static busy screen |
| Audio key click | NOT IMPLEMENTED |
