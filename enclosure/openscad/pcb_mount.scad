// Main PCB (Rev A) mechanical outline: corner notches for the case screws,
// four M2 mounting holes (front-shell standoffs), keep-out zones.
// `projection` export gives the board outline DXF for the PCB CAD tool:
//   openscad -D 'mode="outline"' -o ../../hardware/pcb/cp_main_revA_outline.dxf pcb_mount.scad
include <common.scad>
use <components.scad>

mode = "3d";   // "3d" | "outline"

module pcb_keepouts_2d() {
    // antenna keep-out of the ESP32-S3 module (no copper / no metal below)
    translate([module_xy[0], module_xy[1]]) square([6.5, module_size[1]]);
}

if (mode == "outline") {
    pcb_outline_2d();
} else {
    pcb_model();
    color("red", 0.4) translate([0, 0, pcb_z0 - 0.05]) linear_extrude(0.05) pcb_keepouts_2d();
}
