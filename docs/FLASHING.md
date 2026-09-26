# CryptPass — Flashing

## 1. Ports

| Port | Where | Use |
|---|---|---|
| USB-C (native USB-Serial-JTAG) | device connector | ROM download mode, `idf.py flash`; at runtime: the **transfer protocol** (not a console) |
| UART0 (GPIO43/44) | test pads (P1) / USB-UART connector of the DevKitC (P0) | development console / logs |

## 2. Development units (no eFuses burned)

P0 DevKitC: plug the **USB** connector (native) for flashing; the **UART**
connector shows logs.

```bash
cd firmware
idf.py -p /dev/ttyACM0 flash                 # native USB (ROM download mode, automatic reset)
idf.py -p /dev/ttyUSB0 monitor               # UART console (DevKitC "UART" port or test-pad adapter)
```

P1 board: hold the BOOT test pad low while resetting (EN pad) if automatic
download mode entry does not work; use a 3.3 V USB-UART adapter on the
UART0 pads for logs.

Erase everything (development only — destroys the vault!):
`idf.py -p PORT erase-flash`.

## 3. Updating firmware on a user's device (development or production)

Use the device's own update path — it needs the unlocked device and two
on-device confirmations, and keeps the vault:

```bash
python3 tools/cryptpass_cli.py -p /dev/ttyACM0 firmware build/cryptpass.bin --version 0.9.1
```

Production devices accept only images signed with the manufacturer's secure
boot key and with `secure_version` ≥ the eFuse value (anti-rollback). A new app
that fails to reach the UI is rolled back by the bootloader.

## 4. Production devices

Production devices are programmed only at the factory station
(FACTORY_PROGRAMMING.md). After first boot:

- The ROM runs in **secure download mode**: `esptool` can still write
  (encrypted) flash but cannot read flash or memory, and cannot change security
  eFuses.
- `idf.py flash` of an unsigned or differently-signed bootloader/app renders
  the device unbootable until a correctly signed image is written — use the
  signed release images and `esptool --no-stub` with the documented offsets.
- There is **no** way to read out the vault or to "unlock" a device via USB.

## 5. Flash map (reference)

| Offset | Content |
|---|---|
| 0x0 | bootloader |
| 0x10000 | partition table |
| 0x11000 | NVS (settings, failure counter) |
| 0x17000 | otadata |
| 0x20000 | ota_0 (factory image goes here) |
| 0x320000 | ota_1 |
| 0x620000 | vault (2 slots × 2 MB) — **never overwritten by flashing** |
| 0xA20000 | staging |
