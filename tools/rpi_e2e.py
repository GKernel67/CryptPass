#!/usr/bin/env python3
"""
End-to-end test of the bare-metal Raspberry Pi build in QEMU (raspi2b = BCM2836,
same peripheral map as the Pi 3's BCM2837).

What is exercised (no part of the platform layer is mocked: QEMU emulates the
SoC, and the test drives the real kernel7 image through its serial console):

  boot -> first-run setup on a blank SD data partition -> create vault (Argon2)
  -> add entry -> lock -> wrong password -> unlock
  -> power cycle (QEMU restarted on the same SD image) -> unlock -> search entry
  -> serial transfer link: export -> open the export with pykeepass
  -> build a KeePass-style file with pykeepass (Argon2d 64 MiB) -> import it
  -> power cycle -> unlock with the imported file's password -> find its entries
  -> settings/KV store and failure counter persisted on the SD card
  -> frame buffer screenshots (QEMU screendump), compared with the host simulator

    python3 tools/rpi_e2e.py [--kernel build/rpi/kernel7.elf] [--out build/rpi/e2e]

Requires qemu-system-arm, pykeepass, pillow. Exit code 0 = all checks passed.
"""
import argparse
import hashlib
import json
import os
import re
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))
import cryptpass_cli as cli  # noqa: E402  (frame encoder/parser shared with the host tool)

PW = "orbit lemon crane velvet tundra"
PW_IMPORT = "copper harbor mosaic lantern 42"

KEYS = {
    "OK": b"\t", "ENTER": b"\r", "ESC": b"\x1b", "UP": b"\x1b[A", "DOWN": b"\x1b[B", "RIGHT": b"\x1b[C",
    "LEFT": b"\x1b[D", "HOME": b"\x1b[H", "END": b"\x1b[F", "PGUP": b"\x1b[5~", "PGDN": b"\x1b[6~",
    "MENU": b"\x05", "SYM": b"\x0b", "LOCK": b"\x0c", "CLEAR": b"\x15", "DEL": b"\x7f", "POWER": b"\x10",
    "POWER_HOLD": b"\x18",
}

checks = 0
failures = 0


def check(cond, msg):
    global checks, failures
    checks += 1
    if cond:
        print(f"  ok   {msg}")
    else:
        failures += 1
        print(f"  FAIL {msg}")
    return cond


def free_port():
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    p = s.getsockname()[1]
    s.close()
    return p


def make_sd_image(path):
    """Real image layout from tools/rpi_sdcard.py. QEMU loads the kernel itself, so the
    GPU firmware files in the boot partition are placeholders here."""
    import rpi_sdcard
    files = [("bootcode.bin", b"placeholder"), ("start.elf", b"placeholder"), ("fixup.dat", b"placeholder"),
             ("config.txt", open(os.path.join(ROOT, "rpi/boot/config.txt"), "rb").read()),
             ("kernel7.img", b"placeholder")]
    p1, p1n, _, _ = rpi_sdcard.build(path, files)
    with open(path, "rb") as f:
        f.seek(p1 * 512)
        return hashlib.sha256(f.read(p1n * 512)).digest(), (p1, p1n)


def boot_partition_hash(path, geom):
    with open(path, "rb") as f:
        f.seek(geom[0] * 512)
        return hashlib.sha256(f.read(geom[1] * 512)).digest()


class Pi:
    """One QEMU run of the kernel; serial console over TCP, QMP for screenshots."""

    def __init__(self, kernel, sd, workdir, tag):
        self.port = free_port()
        self.qmp_path = os.path.join(workdir, f"qmp-{tag}.sock")
        self.log_path = os.path.join(workdir, f"serial-{tag}.log")
        if os.path.exists(self.qmp_path):
            os.unlink(self.qmp_path)
        cmd = ["qemu-system-arm", "-M", "raspi2b", "-kernel", kernel,
               "-drive", f"file={sd},if=sd,format=raw", "-display", "none", "-monitor", "none",
               "-serial", f"tcp:127.0.0.1:{self.port},server=on,wait=on",
               "-qmp", f"unix:{self.qmp_path},server=on,wait=off"]
        self.proc = subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
        deadline = time.time() + 10
        while True:
            try:
                self.sock = socket.create_connection(("127.0.0.1", self.port), timeout=1)
                break
            except OSError:
                if time.time() > deadline or self.proc.poll() is not None:
                    raise RuntimeError("QEMU did not start: " + (self.proc.stderr.read() or b"").decode())
                time.sleep(0.1)
        self.sock.settimeout(0.05)
        self.text = ""
        self.raw = bytearray()      # bytes received while the transfer link is active
        self.link = False
        self.lock = threading.Lock()
        self.stop = False
        self.logf = open(self.log_path, "w")
        self.th = threading.Thread(target=self._reader, daemon=True)
        self.th.start()
        self.qmp = None

    def _reader(self):
        while not self.stop:
            try:
                d = self.sock.recv(65536)
            except socket.timeout:
                continue
            except OSError:
                break
            if not d:
                break
            with self.lock:
                if self.link:
                    self.raw += d
                    d = re.sub(rb"[^\n\x20-\x7e]", b"", d)  # keep readable console lines in the log
                t = d.decode("utf-8", errors="replace").replace("\r", "")
                self.text += t
                self.logf.write(t)
                self.logf.flush()

    # ------------------------------------------------------------ console
    def wait_for(self, pattern, timeout=60):
        rx = re.compile(pattern)
        end = time.time() + timeout
        while time.time() < end:
            with self.lock:
                m = rx.search(self.text)
            if m:
                return m
            if self.proc.poll() is not None:
                break
            time.sleep(0.02)
        return None

    def screen(self):
        with self.lock:
            s = re.findall(r"\[ui\] screen=(\S+)", self.text)
        return s[-1] if s else None

    def expect(self, name, timeout=60):
        end = time.time() + timeout
        while time.time() < end:
            if self.screen() == name:
                return True
            time.sleep(0.02)
        return check(False, f"expected screen '{name}', got '{self.screen()}'")

    def send(self, b):
        self.sock.sendall(b)
        time.sleep(0.03)

    def key(self, name, count=1):
        for _ in range(count):
            if name in KEYS:
                self.send(KEYS[name])
                if name == "ESC":
                    time.sleep(0.15)  # lone ESC is recognised after a 60 ms gap
            elif len(name) == 1:
                self.send(name.encode())
            else:
                raise ValueError(name)

    def type(self, text):
        self.send(text.encode())

    def run(self, script):
        """Same mini-language as the host simulator scripts (key/type/expect/wait)."""
        for line in script.strip().splitlines():
            cmd, _, arg = line.strip().partition(" ")
            if cmd == "key":
                parts = arg.split()
                self.key(parts[0], int(parts[1]) if len(parts) > 1 else 1)
            elif cmd == "type":
                self.type(arg)
            elif cmd == "expect":
                if not self.expect(arg, timeout=120):
                    raise RuntimeError(f"script stopped at '{line}'")
            elif cmd == "wait":
                time.sleep(int(arg) / 1000)
            else:
                raise ValueError(line)

    # --------------------------------------------------------------- QMP
    def _qmp(self, execute, arguments=None):
        if self.qmp is None:
            self.qmp = socket.socket(socket.AF_UNIX)
            self.qmp.connect(self.qmp_path)
            self.qmpf = self.qmp.makefile("rw")
            self.qmpf.readline()
            self.qmpf.write(json.dumps({"execute": "qmp_capabilities"}) + "\n")
            self.qmpf.flush()
            self.qmpf.readline()
        msg = {"execute": execute}
        if arguments:
            msg["arguments"] = arguments
        self.qmpf.write(json.dumps(msg) + "\n")
        self.qmpf.flush()
        while True:
            r = json.loads(self.qmpf.readline())
            if "return" in r or "error" in r:
                return r

    def screenshot(self, path):
        time.sleep(0.3)  # let the last flush land
        ppm = path + ".ppm"
        r = self._qmp("screendump", {"filename": ppm})
        if "error" in r:
            raise RuntimeError(r)
        from PIL import Image
        img = Image.open(ppm).convert("RGB")
        img.save(path)
        os.unlink(ppm)
        return img

    # ----------------------------------------------------- transfer link
    def link_on(self):
        with self.lock:
            self.link = True
            self.raw.clear()
        self.parser = cli.Parser()
        self.seq = 0
        self.pending = []

    def link_off(self):
        with self.lock:
            self.link = False

    def frame_send(self, ftype, payload=b""):
        self.seq = (self.seq + 1) & 0xFF
        self.sock.sendall(cli.encode(ftype, self.seq, payload))

    def frame_recv(self, timeout=120):
        end = time.time() + timeout
        while time.time() < end:
            if self.pending:
                return self.pending.pop(0)
            with self.lock:
                data = bytes(self.raw)
                self.raw.clear()
            if data:
                self.pending += self.parser.feed(data)
            else:
                time.sleep(0.01)
        raise TimeoutError("no frame from the device")

    def close(self):
        self.stop = True
        try:
            self.sock.close()
        except OSError:
            pass
        self.proc.terminate()
        try:
            self.proc.wait(5)
        except subprocess.TimeoutExpired:
            self.proc.kill()
        self.logf.close()


def to565(img):
    b = img.convert("RGB").tobytes()
    return [((b[i] >> 3) << 11) | ((b[i + 1] >> 2) << 5) | (b[i + 2] >> 3) for i in range(0, len(b), 3)]


def compare_with_simulator(pi_img, sim_png, label):
    """Pixel-compare everything below the status bar (the Pi has no battery icon)."""
    from PIL import Image
    if not os.path.exists(sim_png):
        print(f"  skip {label}: simulator screenshot not available")
        return
    sim = Image.open(sim_png).convert("RGB")
    if pi_img.size != sim.size:
        check(False, f"{label}: size {pi_img.size} vs simulator {sim.size}")
        return
    w, h = pi_img.size
    a = to565(pi_img.crop((0, 24, w, h)))
    b = to565(sim.crop((0, 24, w, h)))
    diff = sum(1 for x, y in zip(a, b) if x != y)
    check(diff == 0, f"{label}: frame buffer identical to the host simulator below the status bar ({diff} px differ)")


def add_entry(pi, title, user):
    pi.run(f"""
key HOME
key DOWN
key OK
expect list
key MENU
key OK
expect edit
type {title}
key DOWN
type {user}
key DOWN
key MENU
key OK
expect generator
key DOWN 6
key OK
expect edit
key DOWN 5
key OK
expect entry
key ESC
key ESC
expect main
""")


def kv_area_ok(sd_path):
    """Parse the KV copies on the data partition (layout: rpi/src/storage.c)."""
    with open(sd_path, "rb") as f:
        mbr = f.read(512)
        part = None
        for i in range(4):
            e = mbr[446 + 16 * i: 462 + 16 * i]
            if e[4] == 0xDA:
                part = struct.unpack_from("<I", e, 8)[0] * 512
        best = None
        for off in (64 * 1024, 128 * 1024):
            f.seek(part + off)
            hdr = f.read(20)
            if hdr[:4] != b"CPKV":
                continue
            _, seq, blen, crc = struct.unpack_from("<IIII", hdr, 4)
            body = f.read(blen)
            if zlib.crc32(body) & 0xFFFFFFFF == crc and (best is None or seq > best[0]):
                best = (seq, body)
    if best is None:
        return None
    keys, p, body = {}, 0, best[1]
    while p < len(body):
        kl = body[p]
        k = body[p + 1:p + 1 + kl].decode()
        vl = struct.unpack_from("<H", body, p + 1 + kl)[0]
        keys[k] = body[p + 3 + kl:p + 3 + kl + vl]
        p += 3 + kl + vl
    return best[0], keys


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--kernel", default=os.path.join(ROOT, "build/rpi/kernel7.elf"))
    ap.add_argument("--out", default=os.path.join(ROOT, "build/rpi/e2e"))
    ap.add_argument("--sim", default=os.path.join(ROOT, "build/host/cryptpass_sim"))
    args = ap.parse_args()
    os.makedirs(args.out, exist_ok=True)
    work = tempfile.mkdtemp(prefix="cp-rpi-")
    sd = os.path.join(work, "sd.img")
    boot_hash, boot_geom = make_sd_image(sd)
    shots = args.out

    # Reference rendering from the host simulator (same portable UI code).
    simdir = os.path.join(work, "sim")
    os.makedirs(simdir)
    if os.path.exists(args.sim):
        script = os.path.join(work, "ref.sim")
        with open(script, "w") as f:
            f.write("wait 800\nexpect setup\nshot welcome.png\n")
        subprocess.run([args.sim, "--shots", simdir, "--script", script], check=True,
                       stdout=subprocess.DEVNULL)

    print("== 1. first boot on a blank SD card")
    pi = Pi(args.kernel, sd, work, "1")
    try:
        check(pi.wait_for(r"storage: formatting data partition", 30) is not None, "data partition formatted on first boot")
        check(pi.wait_for(r"display: 480x320 RGB565", 30) is not None, "frame buffer allocated through the mailbox")
        check(pi.wait_for(r"ready", 30) is not None, "kernel reached the event loop")
        pi.expect("setup", 30)
        img = pi.screenshot(os.path.join(shots, "rpi_01_welcome.png"))
        check(len(set(to565(img))) > 4, "welcome screen rendered (frame buffer not blank)")
        compare_with_simulator(img, os.path.join(simdir, "welcome.png"), "welcome screen")

        print("== 2. create vault, add entry, lock/unlock")
        pi.run(f"""
key OK
type {PW}
key OK
type {PW}
key OK
expect main
""")
        m = pi.wait_for(r"\[job\] id=\d+ rc=0 (\d+)ms", 5)
        check(m is not None, f"vault created by the worker job ({m.group(1) if m else '?'} ms in QEMU)")
        pi.screenshot(os.path.join(shots, "rpi_02_main.png"))
        add_entry(pi, "GitHub", "octocat")
        pi.run("key LOCK\nexpect lock")
        pi.screenshot(os.path.join(shots, "rpi_03_lock.png"))
        n_jobs = len(re.findall(r"\[job\]", pi.text))
        pi.run("type not the password\nkey OK")
        end = time.time() + 120
        while len(re.findall(r"\[job\]", pi.text)) <= n_jobs and time.time() < end:
            time.sleep(0.05)
        m = re.findall(r"\[job\] id=\d+ rc=(-?\d+)", pi.text)
        check(len(m) > n_jobs and m[-1] != "0", f"wrong password: unlock job failed (rc={m[-1] if m else '?'})")
        check(pi.screen() == "lock", "wrong password rejected (still locked)")
        pi.run(f"type {PW}\nkey OK\nexpect main")
        check(True, "unlocked with the master password")
    finally:
        pi.close()

    kv = kv_area_ok(sd)
    check(kv is not None, "settings/KV store on the SD card has a valid copy (CRC ok)")
    if kv:
        check("fail_cnt" in kv[1], f"failure counter persisted in the KV store (seq {kv[0]}, keys {sorted(kv[1])})")

    print("== 3. power cycle: vault and entry survive on the SD card")
    pi = Pi(args.kernel, sd, work, "2")
    try:
        check(pi.wait_for(r"storage: SD data partition", 30) is not None, "existing data partition mounted")
        check(pi.wait_for(r"storage: formatting", 0.5) is None, "no re-format on second boot")
        pi.run(f"""
expect lock
type {PW}
key OK
expect main
type git
expect list
key OK
expect entry
""")
        pi.screenshot(os.path.join(shots, "rpi_04_entry.png"))
        check(True, "entry 'GitHub' found after power cycle")
        pi.run("key ESC 3\nexpect main")

        print("== 4. export over the serial transfer link -> pykeepass")
        pi.run("key HOME\nkey DOWN 7\nkey OK\nexpect usb")
        pi.screenshot(os.path.join(shots, "rpi_05_transfer.png"))
        pi.link_on()
        pi.frame_send(cli.HELLO, struct.pack("<Q", int(time.time())))
        t, _, pl = pi.frame_recv(10)
        check(t == cli.HELLO_RSP, f"HELLO answered: {pl.decode(errors='replace')!r}")
        pi.frame_send(cli.EXPORT_BEGIN)
        t, _, _ = pi.frame_recv(10)
        check(t == cli.WAIT, "export waits for on-device confirmation")
        pi.expect("confirm", 10)
        pi.send(b"y")  # confirm on the device (terminal key outside a frame)
        t, _, pl = pi.frame_recv(120)
        check(t == cli.EXPORT_INFO, "export started after confirmation")
        size = struct.unpack("<I", pl)[0]
        data = bytearray()
        while True:
            t, _, pl = pi.frame_recv(60)
            if t == cli.EXPORT_CHUNK:
                data += pl
            else:
                break
        check(t == cli.EXPORT_END and hashlib.sha256(data).digest() == pl and len(data) == size,
              f"export complete, SHA-256 verified ({len(data)} bytes)")
        exp = os.path.join(args.out, "rpi_export.kdbx")
        with open(exp, "wb") as f:
            f.write(data)
        from pykeepass import PyKeePass
        kp = PyKeePass(exp, password=PW)
        e = kp.find_entries(title="GitHub", first=True)
        check(e is not None and e.username == "octocat", "pykeepass opens the export and finds GitHub/octocat")
        check(kp.kdbx.header.value.major_version == 4, "export is KDBX 4")
        check(e is not None and len(e.password or "") >= 16, "generated password present in the export")

        print("== 5. import a KeePass file (Argon2d 64 MiB) over the link")
        src = os.path.join(work, "import.kdbx")
        from pykeepass import create_database
        kp2 = create_database(src, password=PW_IMPORT)
        d = kp2.kdbx.header.value.dynamic_header.kdf_parameters.data.dict
        d.M.value = 64 * 1024 * 1024  # KeePass 2.x default: Argon2d, 64 MiB
        d.I.value = 2
        d.P.value = 2
        kp2.kdbx.body.transformed_key = None
        g = kp2.add_group(kp2.root_group, "Finance")
        kp2.add_entry(g, "Bank", "alice", "s3cret-Bank-pw!", url="https://bank.example")
        kp2.add_entry(kp2.root_group, "Email", "alice@example.com", "Em@il-pw-123456")
        kp2.save()
        imp = open(src, "rb").read()
        pi.frame_send(cli.IMPORT_BEGIN, struct.pack("<I", len(imp)) + hashlib.sha256(imp).digest())
        t, _, _ = pi.frame_recv(10)
        check(t == cli.WAIT, "import waits for on-device confirmation")
        pi.expect("confirm", 10)
        pi.send(b"y")
        t, _, _ = pi.frame_recv(30)
        check(t == cli.OK, "import accepted")
        for off in range(0, len(imp), cli.MAX_PAYLOAD):
            pi.frame_send(cli.IMPORT_CHUNK, imp[off:off + cli.MAX_PAYLOAD])
            t, _, _ = pi.frame_recv(30)
            if t != cli.OK:
                break
        pi.frame_send(cli.IMPORT_END)
        t, _, _ = pi.frame_recv(60)
        check(t == cli.OK, f"import staged on the SD card ({len(imp)} bytes)")
        # The device now asks for the backup's password (prompt) and a final confirmation.
        pi.expect("prompt", 30)
        pi.send(PW_IMPORT.encode())
        pi.send(KEYS["OK"])
        pi.expect("confirm", 300)  # after the Argon2d (64 MiB) unlock of the backup
        pi.screenshot(os.path.join(shots, "rpi_06_import_confirm.png"))
        pi.send(b"y")
        pi.expect("usb", 300)
        pi.key("ESC")   # leave transfer mode: the console log resumes
        pi.link_off()
        pi.expect("main", 30)
        pi.run("type ban\nexpect list\nkey OK\nexpect entry")
        pi.screenshot(os.path.join(shots, "rpi_07_imported_entry.png"))
        check(True, "imported entry 'Bank' visible on the device")
        pi.run("key ESC 3\nexpect main\nkey LOCK\nexpect lock")
    finally:
        pi.close()

    print("== 6. power cycle: the imported vault opens with its own password")
    pi = Pi(args.kernel, sd, work, "3")
    try:
        pi.run(f"""
expect lock
type {PW_IMPORT}
key OK
expect main
type ema
expect list
key OK
expect entry
""")
        check(True, "imported entry 'Email' found after power cycle (Argon2d 64 MiB unlock)")
    finally:
        pi.close()

    check(boot_partition_hash(sd, boot_geom) == boot_hash, "FAT boot partition untouched (CryptPass only writes its 0xDA partition)")
    print(f"\n{checks - failures}/{checks} checks passed; screenshots and logs in {shots} and {work}")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
