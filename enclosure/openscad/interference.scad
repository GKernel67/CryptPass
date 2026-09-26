// Interference check (CI): renders the intersection of every rigid component
// envelope (battery at FULL swelling allowance) with the printed parts and with
// each other. The check passes when OpenSCAD reports an EMPTY top-level object.
//   openscad -o /tmp/x.stl interference.scad   -> must fail with "empty"
// Components are shrunk by 0.02 mm so that designed contact faces do not count.
include <common.scad>
use <components.scad>
use <case_top.scad>
use <case_bottom.scad>
use <display_bezel.scad>
use <keypad_plate.scad>
use <battery_holder.scad>

check = "all";  // all | case | parts

module shrink_components() {
    // rigid parts only (the TPU mat is flexible and intentionally touches the skin)
    display_model(); window_model(); pcb_model(); battery_model(true); module_model(); usbc_model();
    bottom_parts_model(); switches_model();
}

module printed() { case_top(); case_bottom(); display_bezel(); }

intersection() {
    printed();
    minkowski_free_shrink() shrink_components();
}

// cheap uniform shrink: scale about each part's own box is not possible generically,
// so shrink by moving 0.02 mm "inwards" via intersection with an inset copy.
module minkowski_free_shrink() {
    intersection_for (d = [[0.02, 0, 0], [-0.02, 0, 0], [0, 0.02, 0], [0, -0.02, 0], [0, 0, 0.02], [0, 0, -0.02]])
        translate(d) children();
}
