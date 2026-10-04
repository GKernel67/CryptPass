# CryptPass — Build Guide

## 1. Toolchain

| Tool | Version used and tested |
|---|---|
| ESP-IDF | **v5.5.5** (tag `v5.5.5`), target `esp32s3` |
| Xtensa GCC | `esp-14.2.0_20260121` (installed by ESP-IDF) |
| mbedTLS | 3.6.6 (bundled with ESP-IDF v5.5.5) |
| Host compiler | GCC 13 (Linux) or Clang 15+ (macOS) with CMake ≥ 3.16 |
| Python | 3.9+ (`pykeepass`, `pillow`, `pyserial` for tools/tests) |
| OpenSCAD | 2021.01 or newer (enclosure) |
| Optional | KeePassXC ≥ 2.7 (`keepassxc-cli`) for the interop test |

## 2. Install ESP-IDF v5.5.5

```bash
mkdir -p ~/esp && cd ~/esp
git clone --depth 1 --branch v5.5.5 --recurse-submodules --shallow-submodules \
    https://github.com/espressif/esp-idf.git
cd esp-idf && ./install.sh esp32s3
. ./export.sh            # every new shell
```

Behind a proxy that blocks `dl.espressif.com`, set
`IDF_PYTHON_CHECK_CONSTRAINTS=no` before `install.sh` / `export.sh`
(the constraints file is only a version pin list).

## 3. Firmware (development configuration)

```bash
cd firmware
idf.py set-target esp32s3
idf.py build
idf.py -p /dev/ttyACM0 flash monitor     # see FLASHING.md for the console port
```

Result (reference build): `build/cryptpass.bin` ≈ 630 KB, fits a 3 MB OTA slot
with 80 % free. The development configuration burns **no eFuses**.

Useful options (`idf.py menuconfig` → *CryptPass*):

| Option | Default | Meaning |
|---|---|---|
| `CP_KDF_TARGET_MS` | 1500 | Argon2 calibration target for new vaults |
| `CP_LCD_SPI_MHZ` | 80 | reduce (e.g. 40) for long bench wires on P0 |
| `CP_BOARD_DEVKIT` | y | tolerate missing charger (P0 bench) |
| `CP_DEVICE_KEY_PROVISION` | n | **irreversible** eFuse HMAC key burn |

## 4. Firmware (production configuration)

```bash
cd firmware
idf.py -B build-prod -D SDKCONFIG=build-prod/sdkconfig \
       -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.production" build
```

The build ends with *"App built but not signed"*: signing happens on the
offline signing station (FACTORY_PROGRAMMING.md §3). Never place the
secure-boot private key in this repository or on a build server.

## 5. Host build, simulator and tests

```bash
export IDF_PATH=~/esp/esp-idf          # optional: reuse its mbedTLS (else fetched from GitHub, v3.6.4)
cmake -S tests -B build/host -DCMAKE_BUILD_TYPE=Debug   # ASan+UBSan on by default
cmake --build build/host -j
(cd build/host && ctest --output-on-failure)
python3 tests/interop/test_interop.py                  # pip install pykeepass
tests/interop/test_keepassxc.sh                        # needs keepassxc-cli
```

Or everything at once: `tools/run_all_tests.sh`.

### Simulator

```bash
build/host/cryptpass_sim --shots /tmp/shots --script tools/simulator/scripts/tour.sim
build/host/cryptpass_sim --state /tmp/cpstate --shots /tmp/shots   # interactive; keeps its "flash" between runs
```

Interactive commands: `type <text>`, `key OK|ESC|UP|DOWN|LEFT|RIGHT|ENTER|MENU|LOCK|DEL|CLEAR|SYM|PGUP|PGDN|HOME|END|POWER|POWER_HOLD [n]`,
`wait <ms>`, `shot <file>`, `expect <screen>`, `power soc=.. usb=.. temp=..`.
After each command the screen is written to `<shots>/live.png`.

### Hardware simulation layers (`tools/simulator/sim_platform.c`)

| Layer | What it simulates | Status |
|---|---|---|
| DISPLAY_SIMULATOR | 480×320 RGB565 frame buffer, flush counting, PNG export | MOCKED |
| KEYPAD_SIMULATOR | logical key events from scripts / stdin (the TCA8418 keymap itself is unit-tested) | MOCKED |
| BATTERY_SIMULATOR | SoC, voltage, charge state, temperatures (`power soc=.. usb=.. temp=..`) | MOCKED |
| FLASH_SIMULATOR | NOR semantics (1→0 programming, 4 KB erase), 16-byte write alignment, byte-level power-cut injection, bit-flip corruption, optional file-backed persistence | MOCKED |
| EFUSE_HMAC_SIMULATOR | device key present/absent, HMAC-SHA256 in software | MOCKED (the real key never exists in software) |
| NVS_SIMULATOR | atomic file-backed key/value store | MOCKED |
| RTC_MEMORY | retained buffer cleared by `sim_power_cycle()` | MOCKED |
| USB_SIMULATOR | captured device→host bytes; frames injected as events | MOCKED |
| OTA_SIMULATOR | size check only (no signature verification) | MOCKED |
| DATABASE_TEST_MODE | `kdbx_tool` create/dump/rewrite for interop tests | host-only tool |

### Regenerating assets

```bash
python3 tools/fontgen.py                       # UI fonts from DejaVu Sans Mono
openscad -o enclosure/stl/case_top.stl enclosure/openscad/case_top.scad   # see ENCLOSURE.md
python3 tools/enclosure_check.py               # interference check
```

## 6. Raspberry Pi bare-metal edition

```bash
sudo apt install gcc-arm-none-eabi libnewlib-arm-none-eabi qemu-system-arm
cmake -S rpi -B build/rpi && cmake --build build/rpi -j     # build/rpi/kernel7.img
python3 tools/rpi_sdcard.py --download-firmware -o cryptpass-rpi.img
python3 tools/rpi_e2e.py                                     # QEMU raspi2b end-to-end test
```

Tested with arm-none-eabi-gcc 13.2.1 (newlib, `thumb/v7ve+simd/hard` multilib)
and QEMU 8.2.2. Details: [RASPBERRY_PI](RASPBERRY_PI.md).

## 7. Continuous integration

`.github/workflows/ci.yml` runs: host tests (ASan/UBSan), pykeepass interop,
ESP-IDF v5.5.5 development + production builds (via the official
`espressif/idf:v5.5.5` container), the Raspberry Pi kernel build + QEMU
end-to-end test, and the OpenSCAD interference check.
