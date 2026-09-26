// Reference models of the purchased components (for assembly + interference
// checks). Nominal datasheet envelopes; see docs/ENCLOSURE.md §2.
include <common.scad>

module display_model() {
    color("black") translate([disp_x0, disp_y0, disp_z0]) cube([disp_w, disp_h, disp_t]);
    color("dimgray") translate([aa_x0, aa_y0, disp_z0 + disp_t - 0.01]) cube([aa_w, aa_h, 0.02]);
}
module window_model() {   // laser-cut 1.0 mm PMMA, 1.5 mm corner radius
    color("lightblue", 0.4) translate([aa_cx, aa_y0 + aa_h / 2, skin_z0]) linear_extrude(window_t) rrect_c(window_w, window_h, 1.5);
}
module pcb_outline_2d() {
    difference() {
        translate([pcb_x0, pcb_y0]) square([pcb_x1 - pcb_x0, pcb_y1 - pcb_y0]);
        for (c = [[pcb_x0, pcb_y0], [pcb_x1 - pcb_notch, pcb_y0], [pcb_x0, pcb_y1 - pcb_notch], [pcb_x1 - pcb_notch, pcb_y1 - pcb_notch]])
            translate(c) square([pcb_notch, pcb_notch]);
        for (h = pcb_holes) translate(h) circle(d = pcb_hole_d);
    }
}
module pcb_model() { color("darkgreen") translate([0, 0, pcb_z0]) linear_extrude(pcb_t) pcb_outline_2d(); }
module battery_model(swollen = false) {
    t = battery_nom + (swollen ? battery_swell : 0);
    color("silver") translate([batt_cx - batt_w / 2, batt_cy - batt_l / 2, batt_z0]) cube([batt_w, batt_l, t]);
}
module module_model() {
    color("gray") translate([module_xy[0], module_xy[1], pcb_z0 - module_size[2]]) cube(module_size);
}
module usbc_model() {
    color("silver") translate([device_width / 2 - usbc_w / 2, pcb_y0 - 1.8, pcb_z0 - usbc_h]) cube([usbc_w, usbc_l, usbc_h]);
}
module bottom_parts_model() {
    // charger + inductor + buck-boost region (tallest 2.2 mm) near USB-C, bottom side
    color("tan") translate([66, 6, pcb_z0 - 2.2]) cube([30, 14, 2.2]);
    // side power button (right edge, bottom side)
    color("white") translate([pcb_x1 - 3.5, button_y - 3, usbc_z - 1.75]) cube([3.5 + 0.8, 6, 3.5]);
    // FPC connector (top side, under the display edge) is flat (1 mm) — included in the display gap
}
module switches_model() {
    color("dimgray") for (k = all_keys()) translate([k[0] - 2.1, k[1] - 1.6, pcb_z1]) cube([4.2, 3.2, switch_h]);
}
module all_components(swollen = true) {
    display_model(); window_model(); pcb_model(); battery_model(swollen); module_model(); usbc_model();
    bottom_parts_model(); switches_model();
}
all_components();
