#!/usr/bin/env python3
"""
CryptPass host tool — computer side of the USB transfer protocol.

The device must be unlocked and in "USB transfer mode"; every request is
confirmed on the device screen.

    pip install pyserial
    python3 tools/cryptpass_cli.py [-p PORT] hello      (PORT: /dev/ttyACM0, /dev/ttyUSB0 for the
                                                         Raspberry Pi build, or socket://host:port)
    python3 tools/cryptpass_cli.py [-p PORT] export backup.kdbx
    python3 tools/cryptpass_cli.py [-p PORT] import backup.kdbx
    python3 tools/cryptpass_cli.py [-p PORT] firmware build/cryptpass.bin --version 0.9.1
    python3 tools/cryptpass_cli.py --selftest

Frames: 'C' 'P' | type | seq | len(LE16) | payload | CRC-32(LE32 over type..payload)
Exported files are standard KDBX 4 databases (open them with KeePassXC).
"""
import argparse
import hashlib
import os
import struct
import sys
import time
import zlib

HELLO, EXPORT_BEGIN = 0x01, 0x10
IMPORT_BEGIN, IMPORT_CHUNK, IMPORT_END = 0x20, 0x21, 0x22
FW_BEGIN, FW_CHUNK, FW_END, ABORT = 0x30, 0x31, 0x32, 0x7F
HELLO_RSP, EXPORT_INFO, EXPORT_CHUNK, EXPORT_END = 0x81, 0x90, 0x91, 0x92
OK, ERROR, WAIT, DENIED = 0xA0, 0xA1, 0xA2, 0xA3
MAX_PAYLOAD = 4096
NAMES = {v: k for k, v in globals().items() if isinstance(v, int) and k.isupper() and k != "MAX_PAYLOAD"}


def encode(ftype, seq, payload=b""):
    if len(payload) > MAX_PAYLOAD:
        raise ValueError("payload too large")
    body = bytes([ftype, seq & 0xFF]) + struct.pack("<H", len(payload)) + payload
    return b"CP" + body + struct.pack("<I", zlib.crc32(body) & 0xFFFFFFFF)


class Parser:
    def __init__(self):
        self.buf = bytearray()

    def feed(self, data):
        self.buf += data
        frames = []
        while True:
            i = self.buf.find(b"CP")
            if i < 0:
                self.buf = self.buf[-1:]
                return frames
            del self.buf[:i]
            if len(self.buf) < 6:
                return frames
            ftype, seq, ln = self.buf[2], self.buf[3], struct.unpack_from("<H", self.buf, 4)[0]
            if ln > MAX_PAYLOAD:
                del self.buf[:2]
                continue
            if len(self.buf) < 10 + ln:
                return frames
            body = bytes(self.buf[2:6 + ln])
            crc = struct.unpack_from("<I", self.buf, 6 + ln)[0]
            if zlib.crc32(body) & 0xFFFFFFFF == crc:
                frames.append((ftype, seq, bytes(self.buf[6:6 + ln])))
                del self.buf[:10 + ln]
            else:
                del self.buf[:2]


class Link:
    def __init__(self, port):
        import serial  # pyserial

        # A device path (/dev/ttyACM0, /dev/ttyUSB0, COM3) or a pyserial URL such as
        # socket://127.0.0.1:4555 (Raspberry Pi build under QEMU, or a serial server).
        self.s = serial.serial_for_url(port, 115200, timeout=0.2)
        self.p = Parser()
        self.seq = 0
        self.pending = []

    def send(self, ftype, payload=b""):
        self.seq = (self.seq + 1) & 0xFF
        self.s.write(encode(ftype, self.seq, payload))

    def recv(self, timeout=120.0):
        end = time.time() + timeout
        while time.time() < end:
            if self.pending:
                return self.pending.pop(0)
            self.pending += self.p.feed(self.s.read(4096))
        raise TimeoutError("no answer from device")

    def expect(self, *types, timeout=120.0, waiting_msg="Confirm on the device…"):
        while True:
            t, seq, pl = self.recv(timeout)
            if t == WAIT:
                print(waiting_msg, flush=True)
                continue
            if t == ERROR:
                code = struct.unpack_from("<i", pl)[0]
                raise RuntimeError(f"device error {code}: {pl[4:].decode(errors='replace')}")
            if t == DENIED:
                raise RuntimeError("denied on the device (or not in USB transfer mode / locked / busy)")
            if t in types:
                return t, pl
            print(f"ignoring unexpected frame {NAMES.get(t, hex(t))}", file=sys.stderr)


def cmd_hello(link, args):
    link.send(HELLO, struct.pack("<Q", int(time.time())))
    _, pl = link.expect(HELLO_RSP, timeout=5)
    print(pl.decode(errors="replace"))


def cmd_export(link, args):
    link.send(EXPORT_BEGIN)
    _, pl = link.expect(EXPORT_INFO, timeout=300)
    size = struct.unpack("<I", pl)[0]
    data = bytearray()
    while True:
        t, pl = link.expect(EXPORT_CHUNK, EXPORT_END, timeout=60)
        if t == EXPORT_CHUNK:
            data += pl
            print(f"\r{len(data) * 100 // max(size, 1)}%", end="", flush=True)
        else:
            break
    print()
    if hashlib.sha256(data).digest() != pl or len(data) != size:
        raise RuntimeError("export checksum mismatch — file discarded")
    with open(args.file, "wb") as f:
        f.write(data)
    print(f"wrote {args.file} ({len(data)} bytes, KDBX 4, protected by your master password)")


def send_file(link, begin, chunk, end, data, extra=b""):
    link.send(begin, struct.pack("<I", len(data)) + hashlib.sha256(data).digest() + extra)
    link.expect(OK, timeout=300)
    for off in range(0, len(data), MAX_PAYLOAD):
        link.send(chunk, data[off:off + MAX_PAYLOAD])
        link.expect(OK, timeout=30)
        print(f"\r{min(off + MAX_PAYLOAD, len(data)) * 100 // len(data)}%", end="", flush=True)
    print()
    link.send(end)
    link.expect(OK, timeout=120)


def cmd_import(link, args):
    data = open(args.file, "rb").read()
    if data[:4] != bytes.fromhex("03d9a29a"):
        raise SystemExit("not a KDBX file")
    send_file(link, IMPORT_BEGIN, IMPORT_CHUNK, IMPORT_END, data)
    print("Backup transferred. Enter its password and confirm on the device.")


def cmd_firmware(link, args):
    data = open(args.file, "rb").read()
    send_file(link, FW_BEGIN, FW_CHUNK, FW_END, data, args.version.encode()[:32])
    print("Firmware verified by the device. Confirm installation on the device.")


def selftest():
    kat = encode(0x21, 7, b"abc")
    assert kat.hex() == "435021070300616263ee3f6664", kat.hex()  # same vector as tests/unit/test_misc.c
    p = Parser()
    frames = p.feed(b"xxCPjunk" + encode(OK, 1) + encode(EXPORT_CHUNK, 2, os.urandom(4096))[:100])
    assert frames == [(OK, 1, b"")]
    assert zlib.crc32(b"123456789") == 0xCBF43926
    print("selftest OK")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("-p", "--port", default="/dev/ttyACM0")
    ap.add_argument("--selftest", action="store_true")
    sub = ap.add_subparsers(dest="cmd")
    sub.add_parser("hello")
    e = sub.add_parser("export"); e.add_argument("file")
    i = sub.add_parser("import"); i.add_argument("file")
    f = sub.add_parser("firmware"); f.add_argument("file"); f.add_argument("--version", default="unknown")
    args = ap.parse_args()
    if args.selftest:
        return selftest()
    if not args.cmd:
        ap.print_help()
        return 2
    link = Link(args.port)
    try:
        {"hello": cmd_hello, "export": cmd_export, "import": cmd_import, "firmware": cmd_firmware}[args.cmd](link, args)
    except KeyboardInterrupt:
        link.send(ABORT)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
