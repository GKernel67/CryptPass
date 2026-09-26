# Main PCB Rev A — layout brief

**Status: NOT IMPLEMENTED (layout not started).** Mechanical outline and
mounting holes are generated from the enclosure model so the PCB and case
cannot drift apart:

```
openscad -D 'mode="outline"' -o hardware/pcb/cp_main_revA_outline.dxf enclosure/openscad/pcb_mount.scad
```

| Parameter | Value |
|---|---|
| Size | 102.0 × 142.0 mm, 8 × 8 mm corner notches (case screws pass by) |
| Stack-up | 4 layers, 1.6 mm FR-4: L1 signal + switch pads, L2 GND, L3 power (3V3/VSYS pours) + matrix rows, L4 signal + components |
| Finish | ENIG (switch pads, future carbon-pill keypad pads) |
| Side 1 (top, faces user) | 56 tactile switches, display FPC connector, nothing taller than 0.5 mm under the display area |
| Side 2 (bottom) | ESP32-S3 module (antenna at the left board edge, 6.5 mm keep-out, no copper/metal under the antenna), charger + inductor at bottom-right near USB-C, buck-boost, fuel gauge, TCA8418, buzzer, side button, battery connector |
| Mounting | 4 × Ø2.2 mm plated holes at (30,8), (78,8), (5.8,95), (102.2,95) in case coordinates — M2 screws into front-shell standoffs |
| USB | 90 Ω differential pair, ≤ 25 mm, ESD part within 5 mm of the connector |
| Charger | thermal pad with ≥ 9 vias to L2; keep ≥ 10 mm from the battery footprint; SW node loop minimal |
| Keypad matrix | rows on L3, columns on L4; 100 pF ESD caps footprints (DNP) on rows |
| Height budget | bottom side ≤ 3.3 mm (enclosure `bottom_comp_h`) |
| DFM | JLCPCB/PCBWay standard 4-layer rules: 0.1 mm/0.1 mm trace/space min (use 0.15), 0.3 mm vias |
| Fiducials | 3 per side; panelised 2-up with mouse bites for SMT |

See `hardware/schematic/NETLIST.md` for connectivity and `docs/GPIO_MAP.md` for pins.
