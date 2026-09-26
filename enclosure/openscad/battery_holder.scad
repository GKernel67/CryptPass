// Battery cradle: thin PETG tray that drops into the back-shell pocket ribs,
// keeps a 0.5 mm air gap on all sides of the pouch, carries a PET insulating
// lid towards the PCB and has a pull-tab slot for service.
include <common.scad>

wall = 0.8;
tray_h = 5.0;

module battery_holder() {
    inner = [batt_w + 1.0, batt_l + 1.0];
    outer = [inner[0] + 2 * wall, inner[1] + 2 * wall];
    translate([batt_cx, batt_cy, batt_z0]) difference() {
        linear_extrude(tray_h) rrect_c(outer[0], outer[1], 1.5);
        translate([0, 0, 0.6]) linear_extrude(tray_h) rrect_c(inner[0], inner[1], 1.0);
        // floor cut-outs (weight, and lets the foam pad touch the pouch)
        translate([0, 0, -0.1]) linear_extrude(1) rrect_c(inner[0] - 10, inner[1] - 16, 3);
        // lead exit (top end) and pull-tab slot (bottom end)
        translate([0, outer[1] / 2, tray_h / 2 + 0.6]) cube([16, 4, tray_h], center = true);
        translate([0, -outer[1] / 2, tray_h / 2 + 0.6]) cube([10, 4, tray_h], center = true);
    }
}

battery_holder();
