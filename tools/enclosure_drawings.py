#!/usr/bin/env python3
"""
Generate dimensioned manufacturing drawings (SVG) for the CryptPass enclosure.
All numbers are evaluated from enclosure/openscad/common.scad (single source of
truth) with a tiny expression evaluator, so drawings never drift from the model.

    python3 tools/enclosure_drawings.py  ->  enclosure/drawings/*.svg
"""
import math
import os
import re

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
SCAD = os.path.join(ROOT, "enclosure/openscad/common.scad")
OUT = os.path.join(ROOT, "enclosure/drawings")


def load_params():
    env = {"max": max, "min": min, "floor": math.floor, "len": len}
    src = open(SCAD).read()
    src = re.sub(r"//[^\n]*", "", src)
    for stmt in src.split(";"):
        m = re.fullmatch(r"\s*([a-z_][a-z0-9_]*)\s*=\s*([^{}=]+?)\s*", stmt, re.S)
        if not m:
            continue
        name, expr = m.group(1), m.group(2).strip()
        py = expr.replace("[", "(").replace("]", ")")
        try:
            env[name] = eval(py, {"__builtins__": {}}, env)
        except Exception:
            pass
    # functions used by drawings (mirrors common.scad)
    p = env
    p["col_cx"] = lambda c: p["device_width"] / 2 - (p["cols"] - 1) * p["key_pitch_x"] / 2 + c * p["key_pitch_x"]
    p["row_cy"] = lambda r: p["rows_top_y"] - p["key_pitch_y"] / 2 - r * p["key_pitch_y"]
    return p


class Svg:
    def __init__(self, w, h, scale):
        self.w, self.h, self.k = w, h, scale
        self.items = []

    def line(self, x1, y1, x2, y2, cls="thin"):
        self.items.append(f'<line class="{cls}" x1="{x1:.2f}" y1="{y1:.2f}" x2="{x2:.2f}" y2="{y2:.2f}"/>')

    def rect(self, x, y, w, h, r=0, cls="thin"):
        self.items.append(f'<rect class="{cls}" x="{x:.2f}" y="{y:.2f}" width="{w:.2f}" height="{h:.2f}" rx="{r:.2f}"/>')

    def circle(self, x, y, r, cls="thin"):
        self.items.append(f'<circle class="{cls}" cx="{x:.2f}" cy="{y:.2f}" r="{r:.2f}"/>')

    def text(self, x, y, s, size=3.2, anchor="middle", rot=0):
        tr = f' transform="rotate({rot} {x:.2f} {y:.2f})"' if rot else ""
        self.items.append(f'<text x="{x:.2f}" y="{y:.2f}" font-size="{size}" text-anchor="{anchor}"{tr}>{s}</text>')

    def dim_h(self, x1, x2, y, label, ext_from=None):
        self.line(x1, y, x2, y, "dim")
        for x in (x1, x2):
            self.line(x, y - 1.5, x, y + 1.5, "dim")
            if ext_from is not None:
                self.line(x, ext_from, x, y, "ext")
        self.text((x1 + x2) / 2, y - 1.2, label)

    def dim_v(self, y1, y2, x, label, ext_from=None):
        self.line(x, y1, x, y2, "dim")
        for y in (y1, y2):
            self.line(x - 1.5, y, x + 1.5, y, "dim")
            if ext_from is not None:
                self.line(ext_from, y, x, y, "ext")
        self.text(x - 1.4, (y1 + y2) / 2, label, rot=-90)

    def save(self, path, title):
        css = (".thin{fill:none;stroke:#000;stroke-width:0.25}.thick{fill:none;stroke:#000;stroke-width:0.5}"
               ".dim{stroke:#1565c0;stroke-width:0.18}.ext{stroke:#1565c0;stroke-width:0.12;stroke-dasharray:1 0.8}"
               ".hid{fill:none;stroke:#888;stroke-width:0.2;stroke-dasharray:1.2 0.8}"
               ".fill{fill:#e8eef7;stroke:#000;stroke-width:0.25}text{font-family:DejaVu Sans,Arial;fill:#000}")
        body = "\n".join(self.items)
        with open(path, "w") as f:
            f.write(f'<svg xmlns="http://www.w3.org/2000/svg" width="{self.w * self.k}mm" height="{self.h * self.k}mm" '
                    f'viewBox="0 0 {self.w} {self.h}"><style>{css}</style><rect x="0" y="0" width="{self.w}" '
                    f'height="{self.h}" fill="#fff"/>{body}<text x="4" y="{self.h - 4}" font-size="3.5">{title} — '
                    f'dimensions in mm, generated from common.scad</text></svg>')


def front(p):
    W, H = p["device_width"], p["device_height"]
    s = Svg(W + 70, H + 60, 1)
    ox, oy = 40, 20
    Y = lambda y: oy + H - y  # flip (drawing y down)
    s.rect(ox, oy, W, H, p["corner_radius"], "thick")
    # display window opening and outline (hidden)
    ow, oh = p["aa_w"] + 2 * p["view_margin"], p["aa_h"] + 2 * p["view_margin"]
    s.rect(ox + p["aa_cx"] - ow / 2, Y(p["aa_y0"] + p["aa_h"] / 2 + oh / 2), ow, oh, 1, "thick")
    s.rect(ox + p["disp_x0"], Y(p["disp_y0"] + p["disp_h"]), p["disp_w"], p["disp_h"], 0, "hid")
    # keys
    for r in range(4):
        for c in range(10):
            s.rect(ox + p["col_cx"](c) - p["key_w"] / 2, Y(p["row_cy"](r) + p["key_h"] / 2), p["key_w"], p["key_h"], 0.8, "fill")
    for start, width in ((0, 1), (1, 1), (2, 1), (3, 4), (7, 1), (8, 1), (9, 1)):
        cx = p["col_cx"](start) + (width - 1) * p["key_pitch_x"] / 2
        kw = p["key_w"] + (width - 1) * p["key_pitch_x"]
        s.rect(ox + cx - kw / 2, Y(p["row_cy"](4) + p["key_h"] / 2), kw, p["key_h"], 0.8, "fill")
    nav = [(W / 2, p["nav_cy"] + p["nav_pitch"]), (W / 2, p["nav_cy"] - p["nav_pitch"]), (W / 2 - p["nav_pitch"], p["nav_cy"]),
           (W / 2 + p["nav_pitch"], p["nav_cy"]), (W / 2, p["nav_cy"])]
    for x, y in nav:
        s.rect(ox + x - 3.5, Y(y + 3.2), 7.0, 6.4, 0.8, "fill")
    for x in (p["col_cx"](0) + 5, p["col_cx"](2) + 3, p["col_cx"](9) - 5):
        s.rect(ox + x - 5.5, Y(p["nav_cy"] + 3.2), 11.0, 6.4, 0.8, "fill")
    for lx, ly in ((33, 12), (75, 12)):
        s.circle(ox + lx, Y(ly), p["led_d"] / 2)
    # dimensions
    s.dim_h(ox, ox + W, oy - 8, f"{W:g}", ext_from=oy)
    s.dim_v(oy, oy + H, ox - 10, f"{H:g}", ext_from=ox)
    s.dim_h(ox + p["aa_cx"] - ow / 2, ox + p["aa_cx"] + ow / 2, Y(p["aa_y0"] + p["aa_h"]) - 3, f"window {ow:.1f}")
    s.dim_v(Y(p["aa_y0"] + p["aa_h"] / 2 + oh / 2), Y(p["aa_y0"] + p["aa_h"] / 2 - oh / 2), ox + W + 8, f"{oh:.1f}", ext_from=ox + W)
    s.dim_h(ox + p["col_cx"](0), ox + p["col_cx"](1), Y(p["row_cy"](4)) + 12, f"pitch {p['key_pitch_x']:g}")
    s.dim_v(Y(p["row_cy"](0)), Y(p["row_cy"](1)), ox + W + 8, f"{p['key_pitch_y']:g}", ext_from=ox + W)
    s.text(ox + W / 2, Y(1) + 6, "USB-C (bottom edge, centred)", 3)
    s.save(os.path.join(OUT, "front_view.svg"), "CryptPass front view (case_top)")


def section(p):
    D = p["device_depth"]
    k = 5.0  # vertical exaggeration (Z x5) so thin layers stay readable
    s = Svg(230, D * k + 45, 1)
    ox, oy = 25, 15
    Z = lambda z: oy + (D - z) * k
    layers = [
        ("back skin", 0, p["back_skin"]), ("foam pad", p["back_skin"], p["batt_z0"]),
        ("battery 10.5 + 1.2 swelling allowance", p["batt_z0"], p["batt_z1"]),
        ("clearance", p["batt_z1"], p["batt_z1"] + p["comp_gap"]),
        ("bottom-side parts (ESP32-S3 module 3.1)", p["batt_z1"] + p["comp_gap"], p["pcb_z0"]),
        ("PCB 1.6", p["pcb_z0"], p["pcb_z1"]), ("display gap / switch actuators", p["pcb_z1"], p["disp_z0"]),
        ("display panel 2.6 (+0.2 gasket)", p["disp_z0"], p["disp_z0"] + p["disp_t"] + p["gasket_t"]),
        ("PMMA window 1.0 + front skin", p["skin_z0"], D),
    ]
    n = len(layers)
    for i, (name, z0, z1) in enumerate(layers):
        s.rect(ox, Z(z1), 70, (z1 - z0) * k, 0, "fill" if i % 2 else "thin")
        ly = oy + 6 + (D * k - 6) * (n - 1 - i) / (n - 1)       # evenly spaced labels, top = front
        s.line(ox + 70, (Z(z1) + Z(z0)) / 2, ox + 82, ly - 1, "ext")
        s.text(ox + 84, ly, f"{name}   z {z0:.1f}–{z1:.1f}", 3.2, "start")
    s.dim_v(Z(D), Z(0), ox - 8, f"{D:g}", ext_from=ox)
    s.line(ox - 3, Z(p["split_z"]), ox + 73, Z(p["split_z"]), "dim")
    s.text(ox + 35, Z(p["split_z"]) - 1, f"parting plane z = {p['split_z']:g}", 3)
    s.text(ox, oy + D * k + 12, "back (z = 0)", 3, "start")
    s.text(ox, oy - 4, f"front (z = {D:g}); keycaps protrude +{p['key_protrude']:g}", 3, "start")
    s.save(os.path.join(OUT, "z_stack.svg"), "CryptPass Z stack-up (Z scale x5)")


if __name__ == "__main__":
    os.makedirs(OUT, exist_ok=True)
    prm = load_params()
    front(prm)
    section(prm)
    print("drawings written to", OUT, "| body", prm["device_width"], "x", prm["device_height"], "x", prm["device_depth"])
