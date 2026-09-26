// Display retainer frame: holds the bare IPS panel against the window/gasket.
// Sits between the PCB top face and the inner face of the front skin (clamped
// by the PCB screws). Locates on four posts of case_top. FPC slot on the right.
include <common.scad>

module display_bezel() {
    b = retainer_border; // left, right, bottom, top
    h = skin_z0 - pcb_z1;             // 3.3 mm
    difference() {
        translate([disp_x0 - b[0], disp_y0 - b[2], pcb_z1]) cube([disp_w + b[0] + b[1], disp_h + b[2] + b[3], h - 0.05]);
        // display pocket
        translate([disp_x0 - fit_clearance, disp_y0 - fit_clearance, pcb_z1 - 0.1]) cube([disp_w + 2 * fit_clearance, disp_h + 2 * fit_clearance, h + 1]);
        // FPC slot on the right edge
        translate([disp_x0 + disp_w - 1, disp_y0 + disp_h / 2 - fpc_w / 2 - 1, pcb_z1 - 0.1]) cube([b[1] + 2, fpc_w + 2, h + 1]);
        // clearance around bosses and standoffs
        for (o = vertical_obstacles()) translate([o[0], o[1], pcb_z1 - 0.1]) cylinder(r = o[2] + 0.4, h = h + 1);
        // locating holes for the skin posts
        for (p = retainer_posts()) translate([p[0], p[1], skin_z0 - 2.0]) cylinder(d = 1.9, h = 3);
    }
}

display_bezel();
