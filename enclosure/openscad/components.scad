// Reference models of the purchased components (for assembly + interference
// checks). Nominal datasheet envelopes; see docs/ENCLOSURE.md §2.
// $eps: inset applied to every envelope (the interference check uses 0.02 mm
// so that designed contact faces are not reported as collisions).
include <common.scad>
$eps = 0;
module box(p, s) { translate(p + [$eps, $eps, $eps]) cube(s - 2 * [$eps, $eps, $eps]); }

module display_model() {
    color("black") box([disp_x0, disp_y0, disp_z0], [disp_w, disp_h, disp_t]);
}
module window_model() {   // laser-cut 1.0 mm PMMA, 1.5 mm corner radius
    color("lightblue", 0.4) translate([aa_cx, aa_y0 + aa_h / 2, skin_z0 + $eps]) linear_extrude(window_t - 2 * $eps)
        rrect_c(window_w - 2 * $eps, window_h - 2 * $eps, 1.5);
}
module pcb_outline_2d() {
    difference() {
        translate([pcb_x0, pcb_y0]) square([pcb_x1 - pcb_x0, pcb_y1 - pcb_y0]);
        for (c = [[pcb_x0, pcb_y0], [pcb_x1 - pcb_notch, pcb_y0], [pcb_x0, pcb_y1 - pcb_notch], [pcb_x1 - pcb_notch, pcb_y1 - pcb_notch]])
            translate(c) square([pcb_notch, pcb_notch]);
        for (h = pcb_holes) translate(h) circle(d = pcb_hole_d);
    }
}
module pcb_model() { color("darkgreen") translate([0, 0, pcb_z0 + $eps]) linear_extrude(pcb_t - 2 * $eps) offset(delta = -$eps) pcb_outline_2d(); }
module battery_model(swollen = false) {
    t = battery_nom + (swollen ? battery_swell : 0);
    color("silver") box([batt_cx - batt_w / 2, batt_cy - batt_l / 2, batt_z0], [batt_w, batt_l, t]);
}
module module_model() {
    color("gray") box([module_xy[0], module_xy[1], pcb_z0 - module_size[2]], module_size);
}
module usbc_model() {
    color("silver") box([device_width / 2 - usbc_w / 2, pcb_y0 - 1.8, pcb_z0 - usbc_h], [usbc_w, usbc_l, usbc_h]);
}
module bottom_parts_model() {
    // charger + inductor + buck-boost region (tallest 2.2 mm) near USB-C, bottom side
    color("tan") box([66, 6, pcb_z0 - 2.2], [30, 14, 2.2]);
    // side power button (right edge, bottom side)
    color("white") box([pcb_x1 - 3.5, button_y - 3, usbc_z - 1.75], [3.5 + 0.8, 6, 3.5]);
    // FPC connector (top side, under the display edge) is flat (1 mm) — included in the display gap
}
module switches_model() {
    color("dimgray") for (k = all_keys()) box([k[0] - 2.1, k[1] - 1.6, pcb_z1], [4.2, 3.2, switch_h]);
}
module all_components(swollen = true) {
    display_model(); window_model(); pcb_model(); battery_model(swollen); module_model(); usbc_model();
    bottom_parts_model(); switches_model();
}
all_components();
