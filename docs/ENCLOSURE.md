# CryptPass — Enclosure

Parametric OpenSCAD model in `enclosure/openscad/` (single source of truth:
`common.scad`), print-ready STLs in `enclosure/stl/`, dimension drawings and
renders in `enclosure/drawings/`, PCB outline DXF in `hardware/pcb/`.

![front view](../enclosure/drawings/front_view.svg)

## 1. Parts

| File | Part | Material (P1) | Notes |
|---|---|---|---|
| `case_top.scad` | front shell: skin with window + 55 key holes, side walls down to the parting plane, tongue, 4 case bosses (M2.5 inserts), 4 PCB standoffs (M2 inserts), USB-C and side-button openings, LED windows, display-retainer posts | PETG | print face down |
| `case_bottom.scad` | back shell: groove for the tongue, counterbored screw holes, battery pocket ribs, buzzer holes, feet and label recesses | PETG | print back down |
| `display_bezel.scad` | display retainer frame (clamps the bare panel between PCB and skin; FPC slot) | PETG (black) | |
| `keypad_plate.scad` | one-piece TPU keypad: 55 caps with engraved legends joined by a 0.6 mm web | TPU 95A | `legends=false` for faster export |
| `battery_holder.scad` | pouch cradle with lead slot and pull-tab slot | PETG | |
| `pcb_mount.scad` | PCB mechanical outline, holes, antenna keep-out; `mode="outline"` exports the DXF | — | |
| `components.scad` | reference envelopes of purchased parts | — | used by assembly + checks |
| `assembly.scad` | full assembly (`explode`, `section`, `show_case`) | — | preview |

## 2. Component envelopes (inputs — do not guess)

| Component | Envelope (mm) | Source / note |
|---|---|---|
| 3.5" IPS panel (ST7796S), landscape | 84.52 × 55.26 × 2.6; active area 73.44 × 48.96, offset 3.30 (left) / 3.15 (bottom); FPC on the right edge | typical datasheet values — confirm with the purchased panel's drawing |
| PMMA window | 80.0 × 53.0 × 1.0, R1.5 corners | laser-cut |
| Battery 105080 | 50 × 80 × 10.5 nominal; **+1.2 mm swelling allowance** (≈ 11 %) | cell datasheets typically allow 8–10 % swelling at end of life |
| PCB | 102 × 142 × 1.6, 8 × 8 corner notches | derived from the case |
| ESP32-S3-WROOM-1 | 25.5 × 18.0 × 3.1 (bottom side) | Espressif datasheet |
| Tallest other bottom-side part | 2.2 (charger inductor) | 4 × 4 × 2.1 molded inductor |
| USB-C receptacle (mid-mount) | 8.94 × 7.35 × 3.26 | GCT USB4105 class |
| Tactile switch | 4.2 × 3.2 × 2.5 | C&K PTS810 class |
| Keycap | 8.8 × 7.6 (nav 7.0 × 6.4, side 11.0 × 6.4), protrudes 1.2 | |
| Screws / inserts | M2.5 × 10 + insert Ø3.6 × 5; M2 × 4 + insert Ø3.2 × 3 | |

## 3. Derivation of the outer size

**Width** — keyboard: 10 keys × 10.0 mm pitch = 100 mm → PCB 102 mm → +0.8 mm
clearance per side → internal 103.6 mm → + 2 × 2.2 mm walls = **108 mm**.

**Height** (inner, from top): 3.0 top margin + 55.3 display + 2.2 gap + 22.0
navigation cluster + 1.3 gap + 45.0 key rows (5 × 9.0) + ≈ 17 bottom zone
(USB-C receptacle, LEDs, screw bosses) = 145.6 mm → + walls = **150 mm**.

**Thickness** (from the back, see `enclosure/drawings/z_stack.svg`):

| z (mm) | Layer |
|---|---|
| 0.0 – 2.0 | back skin |
| 2.0 – 2.5 | foam pad |
| 2.5 – 14.2 | battery 10.5 + 1.2 swelling allowance |
| 14.2 – 14.8 | clearance |
| 14.8 – 18.1 | bottom-side components (ESP32-S3 module 3.1 + margin) |
| 18.1 – 19.7 | PCB |
| 19.7 – 20.2 | gap (switch bodies beside the display) |
| 20.2 – 23.0 | display 2.6 + gasket 0.2 |
| 23.0 – 25.0 | front skin (window pocket 23.0 – 24.0) |
| 25.0 – 26.2 | keycaps above the front face |

**Result: 108 × 150 × 25.0 mm** (26.2 mm over keycaps) — inside the target
envelope for width and thickness; 20 mm *shorter* than the 170 mm target, which
we keep (priority 6, compactness), because nothing needs the extra space.

Clearances: 0.25 mm per side for printed fits, 1.0 mm around the battery,
0.4 mm between the display retainer and bosses, 0.3 mm around keycaps.

## 4. Mechanical features

- **Parting plane** z = 13.0 mm; 1.0 × 1.6 mm tongue on `case_top` into a groove in `case_bottom` (alignment, hides the seam, improves drop resistance).
- **Fasteners**: 4 × M2.5 Torx from the back at the corners (6 mm from the outer edges) into heat-set inserts; 4 × M2 hold the PCB; the display and keypad are clamped by the PCB (no glue → serviceable).
- **Battery**: 52.7 × 82.7 mm rib pocket in the back shell holding a PETG cradle (0.8 mm walls, 0.3 mm air gap per side, 0.5 mm floor with a foam cut-out); the pouch never touches a screw boss or the PCB (PET insulator on the PCB).
- **USB-C**: bottom edge, centred; opening 9.8 × 3.9 mm R1.6 (fits common cable over-moulds ≤ 12.4 × 6.5 mm).
- **Side button**: right wall, y = 120 mm (thumb position when held in the right hand).
- **LEDs**: two Ø1.8 mm windows on the front, bottom zone (charge / unlocked).
- **Buzzer**: six Ø1.2 mm holes in the back shell.
- **Label recess**: 50 × 30 × 0.3 mm on the back for the regulatory label.
- **No fan, no vents** ([THERMAL_DESIGN](THERMAL_DESIGN.md)).

## 5. Interference check

`python3 tools/enclosure_check.py` renders (CGAL) the intersection of every
rigid component envelope — battery at **full swelling allowance** — with every
printed part, selected component pairs, and printed-part pairs. Each pair must
be empty (0.02 mm tolerance for designed contact faces). The check runs in CI.

Latest result: **PASS — 42/42 pairs** (8 component envelopes × 4 printed parts,
6 component pairs, 4 printed-part pairs; battery at +1.2 mm swelling).

The check earned its keep: its first full run found two real design errors,
both now fixed. (1) The battery cradle floor overlapped the pouch. The cradle
floor now replaces the foam layer. (2) The cradle walls collided with the
back-shell rib pocket, which had been sized for the bare battery. The pocket is
now derived from the cradle (`rib_pocket` in `common.scad`).

Designed contacts reported as zero-volume slivers (PCB on standoffs,
PCB on the display retainer, USB-C receptacle face at the wall opening,
bottom-side parts at the pocket top) are expected and pass.

## 6. Printing (P1) and production

See [MANUFACTURING §2](MANUFACTURING.md) for materials, orientation and
settings, and for the switch to injection moulding (≈ 1,000 units).
Design-for-moulding changes planned for production: 2.0 mm nominal walls with
1° draft, ribs at 60 % of wall thickness, bosses cored with gussets, snap
hooks replacing two screws, texture MT-11020 on the front shell, PC/ABS V-0.

## 7. Renders

| | |
|---|---|
| ![iso](../enclosure/drawings/assembly_iso.png) | ![exploded](../enclosure/drawings/assembly_exploded.png) |
| Assembly | Exploded |
| ![section](../enclosure/drawings/assembly_section.png) | ![internals](../enclosure/drawings/internals_iso.png) |
| Section at X = 54 mm | Internals (case hidden) |
