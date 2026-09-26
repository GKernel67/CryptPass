// Battery cradle: thin PETG tray that drops into the back-shell pocket ribs,
// keeps a 0.5 mm air gap on all sides of the pouch, carries a PET insulating
// lid towards the PCB and has a pull-tab slot for service.
include <common.scad>

// The tray floor (0.5 mm) occupies the foam layer z = back_skin .. batt_z0, so
// the pouch still starts at batt_z0; the foam pad sits in the floor cut-out.
tray_h = 5.0;

module battery_holder() {
    inner = [batt_w + 2 * holder_gap, batt_l + 2 * holder_gap];
    floor_t = batt_z0 - back_skin;
    translate([batt_cx, batt_cy, back_skin]) difference() {
        linear_extrude(tray_h) rrect_c(holder_outer[0], holder_outer[1], 1.5);
        translate([0, 0, floor_t]) linear_extrude(tray_h) rrect_c(inner[0], inner[1], 1.0);
        // floor cut-out for the foam pad (and weight)
        translate([0, 0, -0.1]) linear_extrude(floor_t + 0.2) rrect_c(inner[0] - 10, inner[1] - 16, 3);
        // lead exit (top end) and pull-tab slot (bottom end)
        translate([0, holder_outer[1] / 2, tray_h / 2 + floor_t]) cube([16, 4, tray_h], center = true);
        translate([0, -holder_outer[1] / 2, tray_h / 2 + floor_t]) cube([10, 4, tray_h], center = true);
    }
}

battery_holder();
