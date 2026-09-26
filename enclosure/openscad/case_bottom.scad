// Back shell: back skin, side walls up to the parting plane, groove for the
// front-shell tongue, counterbored M2.5 screw holes, battery pocket ribs,
// buzzer holes, rubber-feet and label recesses. Print back-face down.
include <common.scad>

batt_pocket = rib_pocket;   // sized for the battery_holder, not the bare pouch

module case_bottom() {
    difference() {
        union() {
            difference() {
                body_shell_solid(0, split_z);
                cavity(back_skin, split_z + 1);
            }
            // screw bosses
            for (p = case_screw_pos) translate([p[0], p[1], back_skin - 0.01]) cylinder(d = boss_d, h = split_z - back_skin);
            // battery pocket ribs (1 mm wide, 4 mm tall), corners open for the pull-tab and leads
            translate([batt_cx, batt_cy, back_skin - 0.01]) difference() {
                linear_extrude(4) rrect_c(batt_pocket[0] + 2, batt_pocket[1] + 2, 2);
                translate([0, 0, -0.1]) linear_extrude(4.2) rrect_c(batt_pocket[0], batt_pocket[1], 1);
                // gaps for lead exit (top) and finger pull (bottom)
                translate([-9, batt_pocket[1] / 2 - 2, -0.1]) cube([18, 6, 4.3]);
                translate([-6, -batt_pocket[1] / 2 - 4, -0.1]) cube([12, 6, 4.3]);
            }
        }
        // groove / rabbet receiving the case_top tongue
        translate([wall_thickness - lip_width - fit_clearance, wall_thickness - lip_width - fit_clearance, split_z - lip_height - 0.3])
            linear_extrude(lip_height + 0.31)
                rrect(device_width - 2 * (wall_thickness - lip_width - fit_clearance), device_height - 2 * (wall_thickness - lip_width - fit_clearance),
                      corner_radius - wall_thickness + lip_width + fit_clearance);
        // screw holes with counterbore from the back face
        for (p = case_screw_pos) translate([p[0], p[1], -0.1]) {
            cylinder(d = screw_m25_clear, h = split_z + 1);
            cylinder(d = screw_head_d + 0.4, h = screw_head_h + 0.1);
        }
        // buzzer sound holes (buzzer on the PCB bottom side at x=44, y=12)
        for (dx = [-3, 0, 3], dy = [-2, 2]) translate([44 + dx, 12 + dy, -0.1]) cylinder(d = 1.2, h = back_skin + 0.2);
        // rubber feet recesses
        for (p = [[16, 16], [device_width - 16, 16], [16, device_height - 16], [device_width - 16, device_height - 16]])
            translate([p[0], p[1], -0.01]) cylinder(d = 8.4, h = 0.6);
        // regulatory label recess (model, ratings, serial, WEEE symbol)
        translate([device_width / 2 - 25, 40, -0.01]) linear_extrude(0.3) rrect(50, 30, 2);
        // USB-C clearance continues below the parting plane
        translate([device_width / 2, -0.1, usbc_z]) rotate([-90, 0, 0]) linear_extrude(wall_thickness + 1)
            rrect_c(usbc_open[0], usbc_open[1], usbc_r);
    }
}

case_bottom();
