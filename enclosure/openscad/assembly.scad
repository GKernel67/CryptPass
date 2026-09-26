// Full assembly (preview). Parameters:
//   explode  = 0..30   vertical explosion distance
//   section  = true    cut at X = device_width/2 to inspect the Z stack
//   show_case = true
include <common.scad>
use <components.scad>
use <case_top.scad>
use <case_bottom.scad>
use <display_bezel.scad>
use <keypad_plate.scad>
use <battery_holder.scad>

explode = 0;
section = false;
show_case = true;

module assembly() {
    if (show_case) color("#2b2f36") case_bottom();
    translate([0, 0, explode * 0.3]) { battery_holder(); battery_model(false); }
    translate([0, 0, explode * 0.6]) { pcb_model(); module_model(); usbc_model(); bottom_parts_model(); switches_model(); }
    translate([0, 0, explode * 0.8]) { color("#444") display_bezel(); display_model(); }
    translate([0, 0, explode * 1.0]) { window_model(); keypad_plate(); }
    if (show_case) translate([0, 0, explode * 1.3]) color("#3a3f47", 0.9) case_top();
}

if (section) difference() { assembly(); translate([device_width / 2, -1, -1]) cube([device_width, device_height + 2, device_depth + 10]); }
else assembly();
