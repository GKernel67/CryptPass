#!/usr/bin/env bash
# Export STL (print files), PCB outline DXF, preview PNGs and dimension drawings.
#   tools/export_enclosure.sh
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
S="$ROOT/enclosure/openscad"; O="$ROOT/enclosure/stl"; D="$ROOT/enclosure/drawings"
mkdir -p "$O" "$D" "$ROOT/hardware/pcb"
for part in case_top case_bottom display_bezel keypad_plate battery_holder; do
  echo "STL  $part"
  openscad -o "$O/$part.stl" "$S/$part.scad" >/dev/null 2>&1 &
done
wait
openscad -D 'mode="outline"' -o "$ROOT/hardware/pcb/cp_main_revA_outline.dxf" "$S/pcb_mount.scad" >/dev/null 2>&1
# preview renders (need an OpenGL context: xvfb-run on headless machines)
R="--imgsize=1600,1200 --colorscheme=Tomorrow --viewall --autocenter"
xvfb-run -a openscad $R --camera=0,0,0,55,0,25,0 -o "$D/assembly_iso.png" "$S/assembly.scad" >/dev/null 2>&1 || true
xvfb-run -a openscad $R --camera=0,0,0,0,0,0,0 --projection=o -o "$D/assembly_front.png" "$S/assembly.scad" >/dev/null 2>&1 || true
xvfb-run -a openscad $R -D explode=18 --camera=0,0,0,70,0,35,0 -o "$D/assembly_exploded.png" "$S/assembly.scad" >/dev/null 2>&1 || true
xvfb-run -a openscad $R -D section=true --camera=0,0,0,80,0,90,0 --projection=o -o "$D/assembly_section.png" "$S/assembly.scad" >/dev/null 2>&1 || true
xvfb-run -a openscad $R -D show_case=false --camera=0,0,0,55,0,25,0 -o "$D/internals_iso.png" "$S/assembly.scad" >/dev/null 2>&1 || true
python3 "$ROOT/tools/enclosure_drawings.py"
ls -la "$O" "$D"
