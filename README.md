# CryptPass — ESP32-S3 offline hardware password manager

A pocketable, single-purpose, **offline** password vault with a physical
keyboard and a 3.5" IPS display. It stores credentials in a **KeePass KDBX 4**
database (opens in KeePassXC after export) and runs directly on an
**ESP32-S3**. No cloud, no account, no radio in use.

![main menu](docs/images/ui/18_main_phrase.png) ![entry](docs/images/ui/07_entry.png)

| | |
|---|---|
| MCU | ESP32-S3-WROOM-1-N16R8 (16 MB flash, 8 MB octal PSRAM) |
| Display | 3.5" IPS 480×320 ST7796S (SPI), no touch |
| Keyboard | 55-key compact QWERTY + numeric row + D-pad, TCA8418 scanner, side power/lock button |
| Power | 1S 5000 mAh LiPo, BQ25895 charger (USB-C, 1.8 A), MAX17048 gauge, TPS63802 buck-boost |
| Size | 108 × 150 × 25.0 mm (26.2 mm over keycaps), passive cooling (no fan) |
| Firmware | ESP-IDF **v5.5.5**, C11, FreeRTOS, custom renderer |
| Vault | KDBX 4 (AES-256/ChaCha20, Argon2d/id ≤ 6 MiB), device-bound AES-GCM wrap, A/B power-safe slots |
| Runtime (calc.) | ≈ 54 h screen-on; ≈ 3–5 months typical use per charge |

## Status (honest)

| Area | Status |
|---|---|
| Portable core: crypto glue, KDBX 4 read/write, vault model, A/B storage, lockout, quick-unlock, generator, USB protocol, complete UI | **IMPLEMENTED** — host tests (ASan/UBSan) + interop with pykeepass and **KeePassXC 2.7.6** pass |
| ESP32-S3 firmware (drivers, tasks, eFuse device key, OTA, deep sleep, USB link) | **IMPLEMENTED, REQUIRES HARDWARE** — builds with ESP-IDF v5.5.5 (dev + production configs); not yet run on a physical unit |
| Host simulator (display/keypad/battery/USB/flash/eFuse) | **MOCKED** hardware, real firmware logic |
| USB HID "type password" | **NOT IMPLEMENTED** (needs TinyUSB; see SECURITY_AUDIT F-11) |
| Wi-Fi / Bluetooth | **Not included by design** (excluded from the build) |
| Schematic capture, PCB layout, Gerbers | **NOT IMPLEMENTED** — netlist-level design in `hardware/schematic/NETLIST.md` |
| Enclosure | **IMPLEMENTED** — parametric OpenSCAD, STL, drawings, automated interference check; **REQUIRES HARDWARE** fit test |
| Certification | **None obtained** (see MANUFACTURING §6) |
| **Raspberry Pi bare-metal edition** (Pi 2B/3B/3B+/Zero 2 W, no Linux) | **IMPLEMENTED** — boots in QEMU `raspi2b`; end-to-end test 27/27 (vault create/unlock, power cycles, KDBX export opened by pykeepass, KeePass-file import); **REQUIRES HARDWARE** validation on a physical Pi — [RASPBERRY_PI](docs/RASPBERRY_PI.md) |

## Repository

```
docs/        requirements, threat model, architecture, security, hardware, power, thermal,
             database, UI, build/flash/factory, recovery, BOM, cost, manufacturing, tests, audit
firmware/    ESP-IDF project (main/ = ESP32-S3 platform, components/cryptpass_core = portable core)
rpi/         bare-metal Raspberry Pi platform (boot, MMU, UART, mailbox frame buffer, SD, I2C keypad)
tests/       host unit/integration tests + KDBX interop tests
tools/       simulator, USB CLI, font generator, enclosure check/export, build/test scripts
hardware/    BOM CSV, netlist, PCB brief (layout not started)
enclosure/   OpenSCAD sources, STL, drawings
```

## Quick start

```bash
# Host tests + simulator (Linux/macOS)
tools/run_all_tests.sh
build/host/cryptpass_sim --shots /tmp/shots --script tools/simulator/scripts/tour.sim

# Firmware (ESP-IDF v5.5.5)
. ~/esp/esp-idf/export.sh
cd firmware && idf.py set-target esp32s3 && idf.py build
idf.py -p /dev/ttyACM0 flash

# Raspberry Pi bare-metal edition (arm-none-eabi-gcc), SD image, QEMU end-to-end test
cmake -S rpi -B build/rpi && cmake --build build/rpi -j
python3 tools/rpi_sdcard.py --download-firmware -o cryptpass-rpi.img
python3 tools/rpi_e2e.py

# Backup / restore over USB (device unlocked, USB transfer mode, confirm on device)
python3 tools/cryptpass_cli.py export backup.kdbx
```

## Documentation

| Topic | Document |
|---|---|
| What and why | [PRODUCT_REQUIREMENTS](docs/PRODUCT_REQUIREMENTS.md), [DESIGN_REVIEW](docs/DESIGN_REVIEW.md) |
| Security | [THREAT_MODEL](docs/THREAT_MODEL.md), [SECURITY](docs/SECURITY.md), [SECURITY_AUDIT](docs/SECURITY_AUDIT.md), [RECOVERY](docs/RECOVERY.md) |
| Software | [ARCHITECTURE](docs/ARCHITECTURE.md), [DATABASE](docs/DATABASE.md), [UI_DESIGN](docs/UI_DESIGN.md) |
| Hardware | [HARDWARE](docs/HARDWARE.md), [GPIO_MAP](docs/GPIO_MAP.md), [POWER_DESIGN](docs/POWER_DESIGN.md), [THERMAL_DESIGN](docs/THERMAL_DESIGN.md), [BOM](docs/BOM.md) |
| Mechanical | [ENCLOSURE](docs/ENCLOSURE.md) |
| Raspberry Pi edition | [RASPBERRY_PI](docs/RASPBERRY_PI.md) |
| Build & production | [BUILD_GUIDE](docs/BUILD_GUIDE.md), [FLASHING](docs/FLASHING.md), [FACTORY_PROGRAMMING](docs/FACTORY_PROGRAMMING.md), [MANUFACTURING](docs/MANUFACTURING.md), [COST_ESTIMATE](docs/COST_ESTIMATE.md), [TEST_PLAN](docs/TEST_PLAN.md) |

## Security in one paragraph

The vault is a standard KDBX 4 file (password → Argon2 → AES-256/HMAC-SHA-256),
additionally wrapped on the device with AES-256-GCM under a key that requires
both the password-derived key **and** the ESP32-S3's read-protected eFuse HMAC
key, so a flash dump cannot be attacked offline. Failed attempts are counted in
flash before the KDF runs and escalate to 60-minute delays; the vault is never
auto-erased. Production units use Secure Boot V2, XTS-AES-256 flash
encryption, disabled JTAG and secure download mode. Radios are not compiled
in; USB does nothing until you enable transfer mode on the unlocked device and
confirm each request on its screen. The ESP32-S3 is not a secure element: a
lab attacker with fault-injection equipment should be assumed able to extract
keys eventually — then only a strong master password protects the vault. See
[THREAT_MODEL §6](docs/THREAT_MODEL.md).

## Licences

Project code: Apache-2.0 is *proposed* (SPDX headers in the sources; no LICENSE file has been added — choose the project licence before publishing). Vendored: PHC Argon2 (CC0/Apache-2.0),
yxml (MIT), miniz (MIT, host builds only), UI fonts derived from DejaVu Sans
Mono (Bitstream Vera licence, `src/ui/FONT_LICENSE`).
