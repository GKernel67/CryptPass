// Front shell: front skin with display window and key holes, side walls down
// to the parting plane, PCB standoffs (M2 inserts) and case-screw bosses
// (M2.5 heat-set inserts). Print face-down, PETG, 0.2 mm layers, 4 perimeters.
include <common.scad>

module key_holes() {
    for (k = all_keys()) translate([k[0], k[1], skin_z0 - 1])
        linear_extrude(front_skin + 2) rrect_c(k[2] + 2 * key_hole_clear, k[3] + 2 * key_hole_clear, key_r + key_hole_clear);
}

module window_cut() {
    // view opening (AA + margin) with a 45° chamfer on the outside
    ow = aa_w + 2 * view_margin; oh = aa_h + 2 * view_margin;
    translate([aa_cx, aa_y0 + aa_h / 2, 0]) {
        hull() {
            translate([0, 0, skin_z0 + window_t - 0.01]) linear_extrude(0.01) rrect_c(ow, oh, 1);
            translate([0, 0, device_depth + 0.01]) linear_extrude(0.01) rrect_c(ow + 1.6, oh + 1.6, 1.8);
        }
        // pocket for the PMMA window on the inside
        translate([0, 0, skin_z0 - 0.01]) linear_extrude(window_t + 0.02) rrect_c(window_w + 2 * fit_clearance, window_h + 2 * fit_clearance, 1);
    }
}

module case_top() {
    difference() {
        union() {
            difference() {
                body_shell_solid(split_z, device_depth);
                cavity(split_z - 1, skin_z0);
            }
            // tongue below the parting plane (hides the seam, aligns the halves)
            translate([0, 0, split_z - lip_height]) difference() {
                translate([wall_thickness - lip_width, wall_thickness - lip_width, 0])
                    linear_extrude(lip_height) rrect(device_width - 2 * (wall_thickness - lip_width), device_height - 2 * (wall_thickness - lip_width), corner_radius - wall_thickness + lip_width);
                translate([wall_thickness, wall_thickness, -0.1]) linear_extrude(lip_height + 0.2) rrect(device_width - 2 * wall_thickness, device_height - 2 * wall_thickness, corner_radius - wall_thickness);
            }
            // case screw bosses (receive M2.5 heat-set inserts from the parting plane)
            for (p = case_screw_pos) translate([p[0], p[1], split_z]) cylinder(d = boss_d, h = skin_z0 - split_z + 0.01);
            // PCB standoffs: from the skin down to the PCB top face
            for (h = pcb_holes) translate([h[0], h[1], pcb_z1]) cylinder(d = standoff_d, h = skin_z0 - pcb_z1 + 0.01);
            // display retainer locating posts
            for (p = retainer_posts()) translate([p[0], p[1], skin_z0 - 1.5]) cylinder(d = 1.6, h = 1.51);
        }
        key_holes();
        window_cut();
        // insert holes
        for (p = case_screw_pos) translate([p[0], p[1], split_z - 0.01]) cylinder(d = insert_m25_d, h = insert_m25_l);
        for (h = pcb_holes) translate([h[0], h[1], pcb_z1 - 0.01]) cylinder(d = insert_m2_d, h = insert_m2_l);
        // USB-C opening in the bottom wall
        translate([device_width / 2, -0.1, usbc_z]) rotate([-90, 0, 0]) linear_extrude(wall_thickness + 1)
            rrect_c(usbc_open[0], usbc_open[1], usbc_r);
        // side power/lock button opening (right wall)
        translate([device_width - wall_thickness - 0.1, button_y, usbc_z]) rotate([0, 90, 0]) linear_extrude(wall_thickness + 1)
            rrect_c(button_open[1], button_open[0], 0.8);
        // LED windows (thin 0.4 mm skin left for diffusion when printed in light colour; through-holes here)
        for (l = led_xy) translate([l[0], l[1], skin_z0 - 0.1]) cylinder(d = led_d, h = front_skin + 0.2);
        // FPC bend relief on the inner skin right of the display
        translate([disp_x0 + disp_w - 0.5, disp_y0 + disp_h / 2 - fpc_w / 2 - 1, skin_z0 - 0.6]) cube([6, fpc_w + 2, 0.61]);
    }
}

case_top();
