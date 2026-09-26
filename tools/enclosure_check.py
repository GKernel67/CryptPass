#!/usr/bin/env python3
"""
Mechanical interference check for the CryptPass enclosure (OpenSCAD/CGAL).

For every (component envelope, printed part) pair and a few component pairs,
renders the intersection. A pair passes when OpenSCAD reports an empty object.
Component envelopes are inset by $eps = 0.02 mm so designed contact faces pass;
printed-part pairs use the intersection of the part shifted +-0.02 mm in Z.

    python3 tools/enclosure_check.py            # exits 1 on any collision
"""
import itertools
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "enclosure", "openscad")
COMPONENTS = ["display_model()", "window_model()", "pcb_model()", "battery_model(true)", "module_model()",
              "usbc_model()", "bottom_parts_model()", "switches_model()"]
PARTS = ["case_top()", "case_bottom()", "display_bezel()", "battery_holder()"]
COMP_PAIRS = [("battery_model(true)", "module_model()"), ("battery_model(true)", "bottom_parts_model()"),
              ("battery_model(true)", "pcb_model()"), ("display_model()", "pcb_model()"),
              ("display_model()", "switches_model()"), ("usbc_model()", "module_model()")]
# printed parts that must not collide with each other
PART_PAIRS = [("case_top()", "case_bottom()"), ("case_top()", "display_bezel()"),
              ("case_bottom()", "battery_holder()"), ("display_bezel()", "keypad_plate()")]
PART_PAIRS = [(a, f"intersection() {{ translate([0,0,0.02]) {b}; translate([0,0,-0.02]) {b}; }}") for a, b in PART_PAIRS]


def run(a, b, shrink_b=True):
    src = f"""include <{ROOT}/common.scad>
use <{ROOT}/components.scad>
use <{ROOT}/case_top.scad>
use <{ROOT}/case_bottom.scad>
use <{ROOT}/display_bezel.scad>
use <{ROOT}/battery_holder.scad>
use <{ROOT}/keypad_plate.scad>
$eps = 0.02;
intersection() {{ {a}; {b}; }}
"""
    with tempfile.TemporaryDirectory() as d:
        scad, stl = os.path.join(d, "c.scad"), os.path.join(d, "c.stl")
        open(scad, "w").write(src)
        r = subprocess.run(["openscad", "-o", stl, scad], capture_output=True, text=True, timeout=900)
        log = r.stdout + r.stderr
        if "top level object is empty" in log:
            return True, ""
        if not os.path.exists(stl):
            return False, "OpenSCAD error: " + log.strip().splitlines()[-1]
        pts = [tuple(map(float, m)) for m in re.findall(r"vertex\s+(\S+)\s+(\S+)\s+(\S+)", open(stl).read())]
        if not pts:
            return True, "(degenerate contact only)"
        xs, ys, zs = zip(*pts)
        if min(max(xs) - min(xs), max(ys) - min(ys), max(zs) - min(zs)) < 0.05:
            return True, "(contact sliver < 0.05 mm)"
        return False, "overlap bbox x %.2f..%.2f y %.2f..%.2f z %.2f..%.2f" % (min(xs), max(xs), min(ys), max(ys), min(zs), max(zs))


def main():
    from concurrent.futures import ThreadPoolExecutor
    fails = 0
    pairs = [(c, p) for c in COMPONENTS for p in PARTS] + COMP_PAIRS + PART_PAIRS
    with ThreadPoolExecutor(max_workers=os.cpu_count() or 4) as ex:
        results = list(ex.map(lambda ab: (ab, run(*ab)), pairs))
    for (a, b), (ok, info) in results:
        print(("  ok    " if ok else "  FAIL  ") + f"{a:24s} x {b[:22]:22s} {info}", flush=True)
        fails += not ok
    print("enclosure interference check:", "PASS" if not fails else f"{fails} collisions")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
