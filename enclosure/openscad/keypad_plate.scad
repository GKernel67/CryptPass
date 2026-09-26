// One-piece TPU (95A) keypad mat: all keycaps joined by a thin web, sitting
// between the front skin and the PCB tactile switches. Legends are engraved
// 0.4 mm (fill with paint or leave as tactile relief).
// Print: TPU 95A, 0.12 mm layers for the legends, caps up (web on the bed).
include <common.scad>

legends = true;
MAIN = [["1","2","3","4","5","6","7","8","9","0"], ["Q","W","E","R","T","Y","U","I","O","P"],
        ["A","S","D","F","G","H","J","K","L","DEL"], ["⇧","Z","X","C","V","B","N","M",".","⏎"]];
ROW5 = ["FN", "SYM", "@", "SPACE", "-", "/", ","];
NAV = ["▲", "▼", "◀", "▶", "OK", "ESC", "MENU", "LOCK"];

web_z0 = skin_z0 - web_t;                 // web directly behind the skin
cap_z0 = pcb_z1 + switch_h;               // cap bottom rests on the switch actuator
cap_top = device_depth + key_protrude;

module cap(k, label) {
    translate([k[0], k[1], 0]) difference() {
        union() {
            // plunger (sits on the actuator) + body through the skin
            translate([0, 0, cap_z0]) linear_extrude(web_z0 - cap_z0 + 0.01) rrect_c(3.0, 2.4, 0.5);
            translate([0, 0, web_z0]) linear_extrude(cap_top - web_z0) rrect_c(k[2], k[3], key_r);
        }
        if (legends) translate([0, 0, cap_top - 0.4]) linear_extrude(0.5)
            text(label, size = len(label) > 2 ? 2.0 : (len(label) > 1 ? 2.4 : 3.6), font = "DejaVu Sans:style=Bold",
                 halign = "center", valign = "center");
    }
}

module web_outline() {
    y0 = row_cy(4) - key_h / 2 - 1.5;
    y1 = disp_y0 - retainer_border[2] - 0.4;
    difference() {
        translate([wall_thickness + 0.6, y0]) square([device_width - 2 * wall_thickness - 1.2, y1 - y0]);
        for (o = vertical_obstacles()) translate([o[0], o[1]]) circle(r = o[2] + 0.5);
        for (h = pcb_holes) translate(h) circle(r = standoff_d / 2 + 0.5);
    }
}

module keypad_plate() {
    color("dimgray") translate([0, 0, web_z0]) linear_extrude(web_t) web_outline();
    mk = main_keys();
    nk = nav_keys();
    color("gainsboro") {
        for (i = [0:39]) cap(mk[i], MAIN[floor(i / 10)][i % 10]);
        for (i = [0:6]) cap(mk[40 + i], ROW5[i]);
        for (i = [0:7]) cap(nk[i], NAV[i]);
    }
}

keypad_plate();
