#!/usr/bin/env python3
"""
Build a bootable SD card image for the bare-metal Raspberry Pi build.

    python3 tools/rpi_sdcard.py --firmware DIR [--kernel build/rpi/kernel7.img] [-o cryptpass-rpi.img]
    python3 tools/rpi_sdcard.py --download-firmware [...]     # fetch the 3 GPU files from GitHub
    python3 tools/rpi_sdcard.py --selftest                     # verify the FAT32 writer (needs pyfatfs)

Layout (MBR):
    p1  FAT32 (0x0C)  64 MiB  bootcode.bin, start.elf, fixup.dat, config.txt, kernel7.img
    p2  0xDA          63 MiB  CryptPass data (settings, vault A/B, import staging), see rpi/src/storage.c

Write it with:  sudo dd if=cryptpass-rpi.img of=/dev/sdX bs=4M conv=fsync   (or Raspberry Pi Imager,
"Use custom"). The GPU firmware files are Broadcom's (redistributable, not part of this repository):
https://github.com/raspberrypi/firmware/tree/master/boot
"""
import argparse
import os
import struct
import sys
import tempfile
import urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FW_FILES = ("bootcode.bin", "start.elf", "fixup.dat")
FW_URL = "https://raw.githubusercontent.com/raspberrypi/firmware/master/boot/"
SECTOR = 512


def short_name(name):
    base, _, ext = name.upper().partition(".")
    if not (1 <= len(base) <= 8 and len(ext) <= 3) or not all(c.isalnum() or c in "_-" for c in base + ext):
        raise ValueError(f"{name}: not an 8.3 file name")
    return base.ljust(8).encode() + ext.ljust(3).encode()


def fat32_image(total_sectors, hidden, files, label=b"CPBOOT"):
    """Return the bytes of a FAT32 volume (1 sector per cluster) holding `files` [(name, data)]
    in the root directory, each stored contiguously."""
    reserved, nfats, spc = 32, 2, 1
    fatsz = 1
    while True:  # FAT size fixed point
        clusters = (total_sectors - reserved - nfats * fatsz) // spc
        need = (clusters + 2) * 4 // SECTOR + 1
        if need <= fatsz:
            break
        fatsz = need
    if clusters < 65525:
        raise ValueError("volume too small for FAT32")
    img = bytearray(total_sectors * SECTOR)
    bs = bytearray(SECTOR)
    bs[0:3] = b"\xEB\x58\x90"
    bs[3:11] = b"CRYPTPAS"
    struct.pack_into("<HBHBHHBHHHII", bs, 11, SECTOR, spc, reserved, nfats, 0, 0, 0xF8, 0, 63, 255, hidden,
                     total_sectors)
    struct.pack_into("<IHHIHH", bs, 36, fatsz, 0, 0, 2, 1, 6)
    bs[64] = 0x80
    bs[66] = 0x29
    struct.pack_into("<I", bs, 67, 0x43505049)
    bs[71:82] = label.ljust(11)
    bs[82:90] = b"FAT32   "
    bs[510:512] = b"\x55\xAA"
    fsinfo = bytearray(SECTOR)
    struct.pack_into("<I", fsinfo, 0, 0x41615252)
    struct.pack_into("<I", fsinfo, 484, 0x61417272)
    struct.pack_into("<I", fsinfo, 508, 0xAA550000)

    data_start = reserved + nfats * fatsz
    fat = [0x0FFFFFF8, 0x0FFFFFFF, 0x0FFFFFFF]  # media, reserved, root directory (cluster 2)
    root = bytearray(SECTOR * spc)
    entries = [label.ljust(11) + bytes([0x08]) + bytes(20)]
    nxt = 3
    date = ((2026 - 1980) << 9) | (1 << 5) | 1
    for name, data in files:
        n = max(1, -(-len(data) // (SECTOR * spc)))
        first = nxt
        for c in range(first, first + n):
            fat.append(c + 1 if c < first + n - 1 else 0x0FFFFFFF)
        off = (data_start + (first - 2) * spc) * SECTOR
        img[off:off + len(data)] = data
        nxt += n
        e = bytearray(32)
        e[0:11] = short_name(name)
        e[11] = 0x20
        if name == name.lower():
            e[12] = 0x18  # NT case flags: base + extension stored as lower case
        struct.pack_into("<HHHHHHHI", e, 14, 0, date, date, first >> 16, 0, date, first & 0xFFFF, len(data))
        entries.append(bytes(e))
    if len(entries) * 32 > len(root):
        raise ValueError("too many files for one root directory cluster")
    for i, e in enumerate(entries):
        root[i * 32:(i + 1) * 32] = e
    if nxt - 2 > clusters:
        raise ValueError("files do not fit")
    roff = data_start * SECTOR
    img[roff:roff + len(root)] = root
    struct.pack_into("<II", fsinfo, 488, clusters - (nxt - 2), nxt)
    fat_bytes = bytearray(fatsz * SECTOR)
    struct.pack_into(f"<{len(fat)}I", fat_bytes, 0, *fat)
    for k in range(nfats):
        o = (reserved + k * fatsz) * SECTOR
        img[o:o + len(fat_bytes)] = fat_bytes
    for base in (0, 6):  # boot sector + backup
        img[base * SECTOR:(base + 1) * SECTOR] = bs
        img[(base + 1) * SECTOR:(base + 2) * SECTOR] = fsinfo
    return img


def build(out, files, total_mb=128, boot_mb=64):
    """MBR image of total_mb (a power of two, so QEMU accepts it as an SD card);
    the data partition takes everything after the boot partition."""
    p1 = 2048
    p1n = boot_mb * 2048
    p2 = p1 + p1n
    total = total_mb * 2048
    p2n = total - p2
    mbr = bytearray(SECTOR)
    for i, (typ, start, n) in enumerate(((0x0C, p1, p1n), (0xDA, p2, p2n))):
        o = 446 + 16 * i
        mbr[o + 4] = typ
        mbr[o + 1:o + 4] = b"\xFE\xFF\xFF"  # CHS: use LBA
        mbr[o + 5:o + 8] = b"\xFE\xFF\xFF"
        struct.pack_into("<II", mbr, o + 8, start, n)
    struct.pack_into("<I", mbr, 440, 0x43505249)  # disk signature
    mbr[510:512] = b"\x55\xAA"
    with open(out, "wb") as f:
        f.write(mbr)
        f.seek(p1 * SECTOR)
        f.write(fat32_image(p1n, p1, files))
        f.truncate(total * SECTOR)  # data partition left zeroed: formatted by CryptPass on first boot
    return p1, p1n, p2, p2n


def selftest():
    from fs.errors import ResourceNotFound  # noqa: F401  (pyfatfs depends on PyFilesystem2)
    from pyfatfs.PyFatFS import PyFatFS
    tmp = tempfile.mkdtemp()
    files = [("bootcode.bin", os.urandom(52000)), ("start.elf", os.urandom(2900000)), ("fixup.dat", os.urandom(7300)),
             ("config.txt", b"arm_64bit=0\n"), ("kernel7.img", os.urandom(290000))]
    img = os.path.join(tmp, "t.img")
    p1, p1n, _, _ = build(img, files)
    part = os.path.join(tmp, "p1.img")
    with open(img, "rb") as f, open(part, "wb") as g:
        f.seek(p1 * SECTOR)
        g.write(f.read(p1n * SECTOR))
    fs = PyFatFS(part, read_only=True)
    # FAT is case-insensitive; pyfatfs shows 8.3 names upper-case (it ignores the NT case flags)
    names = sorted(n.lower() for n in fs.listdir("/"))
    assert names == sorted(n for n, _ in files), names
    for n, d in files:
        assert fs.readbytes("/" + n.upper()) == d, n
    fs.close()
    print(f"selftest OK: pyfatfs reads back {len(files)} files from the FAT32 boot partition")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--kernel", default=os.path.join(ROOT, "build/rpi/kernel7.img"))
    ap.add_argument("--config", default=os.path.join(ROOT, "rpi/boot/config.txt"))
    ap.add_argument("--firmware", help="directory with bootcode.bin, start.elf, fixup.dat")
    ap.add_argument("--download-firmware", action="store_true", help=f"fetch them from {FW_URL}")
    ap.add_argument("-o", "--out", default="cryptpass-rpi.img")
    ap.add_argument("--selftest", action="store_true")
    a = ap.parse_args()
    if a.selftest:
        return selftest()
    fw = {}
    if a.download_firmware:
        for n in FW_FILES:
            print(f"downloading {n} ...")
            with urllib.request.urlopen(FW_URL + n, timeout=120) as r:
                fw[n] = r.read()
    elif a.firmware:
        for n in FW_FILES:
            with open(os.path.join(a.firmware, n), "rb") as f:
                fw[n] = f.read()
    else:
        ap.error("need --firmware DIR or --download-firmware (GPU boot files, see --help)")
    with open(a.kernel, "rb") as f:
        kernel = f.read()
    with open(a.config, "rb") as f:
        config = f.read()
    files = [(n, fw[n]) for n in FW_FILES] + [("config.txt", config), ("kernel7.img", kernel)]
    build(a.out, files)
    print(f"wrote {a.out}: FAT32 boot partition ({', '.join(n for n, _ in files)}) + 63 MiB CryptPass data partition (128 MiB image)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
