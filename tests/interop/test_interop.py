#!/usr/bin/env python3
"""
KDBX 4 interoperability tests between the CryptPass core (via build/host/kdbx_tool)
and pykeepass (an independent Python implementation using argon2-cffi and
pycryptodome).

    python3 tests/interop/test_interop.py [path/to/kdbx_tool]

Covers: CryptPass -> pykeepass (all cipher/compression/KDF variants),
pykeepass -> CryptPass (history, attachments, protected custom fields, Argon2d
with parallelism 2), CryptPass rewrite of a pykeepass file -> pykeepass, and the
device KDF-memory limit.
"""
import os
import subprocess
import sys
import tempfile

from pykeepass import PyKeePass, create_database

TOOL = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), "../../build/host/kdbx_tool")
FAILS = 0


def check(cond, msg):
    global FAILS
    if not cond:
        FAILS += 1
        print("  FAIL:", msg)


def tool(*args, expect_ok=True):
    r = subprocess.run([TOOL, *args], capture_output=True, text=True)
    if expect_ok and r.returncode != 0:
        raise RuntimeError(f"kdbx_tool {args[0]} failed: {r.stderr}")
    return r


def parse_dump(text):
    entries, cur, meta = [], None, {}
    for line in text.splitlines():
        if line == "entry":
            cur = {"fields": {}}
            entries.append(cur)
            continue
        if cur is None:
            k, _, v = line.partition("=")
            meta.setdefault(k, []).append(v)
            continue
        if line.startswith("  "):
            k, _, v = line.strip().partition("=")
            if k.startswith("field["):
                cur["fields"][k[6:].split("]")[0]] = v
            else:
                cur[k] = v
                cur["_last"] = k
        else:  # continuation of a multi-line value
            cur[cur["_last"]] += "\n" + line
    return meta, entries


EXPECTED = {
    "Google": ("alice@example.com", "Xk7p-Q2#m!9zL", "https://google.com", "Recovery codes:\n1234 5678", ["Favorite"]),
    "HDFC Bank": ("alice1990", "p@$$w0rd<&>\"'", "https://hdfcbank.com", None, ["bank", "Favorite"]),
    "Mail – ünïcödé ✓": ("ålice", "パスワード🔑", None, "multi\nline\nnotes", []),
    "db01 root": ("root", None, "ssh://db01", None, ["ops"]),
    "Root entry": (None, "rootpw", None, None, []),
}


def test_cryptpass_to_pykeepass(tmp):
    variants = [
        ("aes", "gzip", "argon2d"), ("chacha", "gzip", "argon2d"), ("aes", "none", "argon2id"),
        ("chacha", "none", "aeskdf"), ("aes", "gzip", "aeskdf"),
    ]
    for v in variants:
        path = os.path.join(tmp, "cp_%s.kdbx" % "_".join(v))
        tool("create", path, "correct horse", *v)
        kp = PyKeePass(path, password="correct horse")
        print("  variant", v, "->", kp.version, kp.encryption_algorithm, kp.kdf_algorithm)
        check(kp.version == (4, 0), "version")
        check(kp.encryption_algorithm == ("chacha20" if v[0] == "chacha" else "aes256"), "cipher")
        check(kp.database_name == 'Interop <Test> & "DB"', "db name")
        got = {e.title: e for e in kp.entries}
        check(set(got) == set(EXPECTED), "entry set %s" % sorted(got))
        for title, (user, pw, url, notes, tags) in EXPECTED.items():
            e = got.get(title)
            if e is None:
                continue
            check(e.username == user, f"{title} user {e.username!r}")
            check(e.password == pw, f"{title} password")
            check(e.url == url, f"{title} url")
            check(e.notes == notes, f"{title} notes {e.notes!r}")
            check(sorted(e.tags or []) == sorted(tags), f"{title} tags {e.tags}")
        g = got["Google"]
        check(g.get_custom_property("Recovery email") == "bob@example.com", "custom field")
        check(g.otp == "otpauth://totp/x?secret=JBSWY3DPEHPK3PXP", "protected custom field (otp)")
        check(got["db01 root"].group.path == ["Work", "Servers"], "nested group")
        check([x.path for x in kp.groups] == [[], ["Personal"], ["Work"], ["Work", "Servers"], ["Banking"], ["Email"], ["Other"]], "groups")


def make_pykeepass_db(path, mem=1024 * 1024, par=2):
    kp = create_database(path, password="pykeepass pw")
    d = kp.kdbx.header.value.dynamic_header.kdf_parameters.data.dict
    d.M.value = mem
    d.I.value = 3
    d.P.value = par
    kp.kdbx.body.transformed_key = None  # force re-derivation with new params
    g = kp.add_group(kp.root_group, "Finance")
    sub = kp.add_group(g, "Cards & <Loans>")
    e = kp.add_entry(g, "Bank", "bob", "s3cr3t!é", url="https://bank.example", notes="note & <xml>", tags=["x", "Favorite"])
    e.set_custom_property("PIN", "4321", protect=True)
    e.set_custom_property("Branch", "Pune")
    e.save_history()
    e.password = "n3w-p4ss"
    kp.add_entry(sub, "Visa", "bob", "4111111111111111")
    kp.add_entry(kp.root_group, "Empty", "", "")
    att = kp.add_binary(b"attachment data")
    e.add_attachment(att, "file.txt")
    kp.save()
    return kp


def test_pykeepass_to_cryptpass(tmp):
    path = os.path.join(tmp, "py.kdbx")
    make_pykeepass_db(path)
    kp = PyKeePass(path, password="pykeepass pw")  # sanity: pykeepass reads its own file
    check(kp.find_entries(title="Bank", first=True).password == "n3w-p4ss", "pykeepass self-read")
    out = tool("dump", path, "pykeepass pw").stdout
    meta, entries = parse_dump(out)
    by = {e["title"]: e for e in entries}
    check(set(by) == {"Bank", "Visa", "Empty"}, "titles %s" % sorted(by))
    b = by.get("Bank", {})
    check(b.get("password") == "n3w-p4ss", "current password (not history)")
    check(b.get("user") == "bob", "user")
    check(b.get("notes") == "note & <xml>", "notes %r" % b.get("notes"))
    check(b.get("url") == "https://bank.example", "url")
    check(b.get("favorite") == "1", "favorite tag")
    check(b["fields"].get("PIN") == "4321", "protected custom field")
    check(b["fields"].get("Branch") == "Pune", "plain custom field")
    check(by.get("Visa", {}).get("group", "").endswith("/Finance/Cards & <Loans>"), "nested group")
    check(meta.get("report.history") == ["1"], "history reported %s" % meta.get("report.history"))
    check(meta.get("report.attachments") == ["1"], "attachment reported %s" % meta.get("report.attachments"))
    # CryptPass rewrite -> pykeepass
    out_path = os.path.join(tmp, "py_rewritten.kdbx")
    tool("rewrite", path, "pykeepass pw", out_path)
    kp2 = PyKeePass(out_path, password="pykeepass pw")
    e = kp2.find_entries(title="Bank", first=True)
    check(e is not None and e.password == "n3w-p4ss", "rewritten password")
    check(e is not None and e.get_custom_property("PIN") == "4321", "rewritten protected field")
    check(kp2.find_groups(name="Cards & <Loans>", first=True) is not None, "rewritten group")
    check(len(e.history) == 0 if e else False, "history dropped on rewrite (documented)")


def test_wrong_password_and_limits(tmp):
    path = os.path.join(tmp, "cp.kdbx")
    tool("create", path, "right")
    r = tool("dump", path, "wrong", expect_ok=False)
    check(r.returncode != 0 and "Wrong password" in r.stderr, "wrong password detected: %s" % r.stderr)
    # KeePassXC/pykeepass default 64 MiB Argon2 exceeds the device limit (documented)
    big = os.path.join(tmp, "big.kdbx")
    make_pykeepass_db(big, mem=64 * 1024 * 1024, par=2)
    r = tool("dump", big, "pykeepass pw", expect_ok=False)
    check(r.returncode != 0 and "too large" in r.stderr, "KDF limit enforced: %s" % r.stderr)
    # corrupted file
    data = bytearray(open(path, "rb").read())
    data[len(data) // 2] ^= 0x40
    bad = os.path.join(tmp, "bad.kdbx")
    open(bad, "wb").write(bytes(data))
    r = tool("dump", bad, "right", expect_ok=False)
    check(r.returncode != 0 and "corrupted" in r.stderr.lower(), "corruption detected: %s" % r.stderr)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        for t in (test_cryptpass_to_pykeepass, test_pykeepass_to_cryptpass, test_wrong_password_and_limits):
            before = FAILS
            print(t.__name__)
            t(tmp)
            print("  ->", "ok" if FAILS == before else "FAIL")
    print("interop:", "PASS" if FAILS == 0 else f"{FAILS} failures")
    sys.exit(1 if FAILS else 0)
