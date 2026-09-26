// =============================================================================
// CryptPass handheld — shared parameters (all dimensions in mm)
// Every part file includes this. Change dimensions here only.
// Derivation of every value: docs/ENCLOSURE.md §2–3.
//
// Coordinate system: X = width (left→right), Y = height (bottom→top, USB-C at
// Y=0), Z = thickness (back face Z=0 → front face Z=device_depth).
// =============================================================================

$fn = 40;

// ---------------------------------------------------------------- envelope
device_width   = 108;     // X
device_height  = 150;     // Y
device_depth   = 25.0;    // Z, body without keycaps
corner_radius  = 7;
edge_chamfer   = 1.0;

wall_thickness = 2.2;     // side walls (PETG prototype; 2.0 for moulding)
front_skin     = 2.0;     // front wall
back_skin      = 2.0;     // back wall
split_z        = 13.0;    // parting plane between case_bottom and case_top
lip_width      = 1.0;     // tongue on case_top, groove in case_bottom
lip_height     = 1.6;
fit_clearance  = 0.25;    // FDM fit clearance per side

// ---------------------------------------------------------------- z stack (from back)
foam_back      = 0.5;
battery_nom    = 10.5;    // 105080 pouch nominal thickness
battery_swell  = 1.2;     // ≈11 % swelling allowance (docs/POWER_DESIGN.md §6)
batt_z0        = back_skin + foam_back;                 // 2.5
batt_z1        = batt_z0 + battery_nom + battery_swell; // 14.2
comp_gap       = 0.6;     // battery pocket top -> tallest bottom-side component
bottom_comp_h  = 3.3;     // ESP32-S3-WROOM-1 (3.1 ± 0.15) + margin
pcb_t          = 1.6;
pcb_z0         = batt_z1 + comp_gap + bottom_comp_h;    // 18.1 (PCB bottom face)
pcb_z1         = pcb_z0 + pcb_t;                        // 19.7 (PCB top face)
skin_z0        = device_depth - front_skin;             // 23.0 (inner face of front skin)

// ---------------------------------------------------------------- display (bare IPS panel, landscape)
disp_w = 84.52;  disp_h = 55.26;  disp_t = 2.6;
aa_w   = 73.44;  aa_h   = 48.96;
aa_left = 3.30;  aa_bottom = 3.15;    // active-area offset inside outline (FPC on the right)
disp_gap_pcb   = 0.5;
disp_z0        = pcb_z1 + disp_gap_pcb;                 // 20.2
gasket_t       = 0.2;
window_t       = 1.0;                                   // PMMA / cover glass
window_w = 80.0; window_h = 53.0;
view_margin = 0.5;                                      // opening = AA + margin
fpc_w = 20;                                             // FPC exits right edge, folds to PCB
retainer_border = [3.0, 3.0, 1.5, 2.0];                // display retainer frame: left, right, bottom, top

// display placement: active area centred horizontally, top margin 3 mm
aa_cx      = device_width / 2;
disp_top_y = device_height - wall_thickness - 3.0;
disp_x0    = aa_cx - aa_w / 2 - aa_left;
disp_y0    = disp_top_y - disp_h;
aa_x0      = disp_x0 + aa_left;
aa_y0      = disp_y0 + aa_bottom;

// ---------------------------------------------------------------- keypad (docs/HARDWARE.md §4)
key_pitch_x = 10.0;  key_pitch_y = 9.0;
key_w = 8.8;  key_h = 7.6;  key_r = 0.8;
key_hole_clear = 0.3;          // per side
key_protrude = 1.2;            // above front face
switch_h = 2.5;                // SMD tactile, actuator top above PCB
web_t = 0.6;                   // TPU web thickness
cols = 10;
rows_top_y = disp_y0 - 2.2 - 22 - 1.3;       // top edge of the numeric row
function row_cy(r) = rows_top_y - key_pitch_y / 2 - r * key_pitch_y;   // r = 0..4
function col_cx(c) = device_width / 2 - (cols - 1) * key_pitch_x / 2 + c * key_pitch_x;
nav_cy = disp_y0 - 2.2 - 11;   // centre of the navigation cluster
nav_pitch = 8.0;
nav_key = [7.0, 6.4];
nav_side_key = [11.0, 6.4];

// Row 5: FN SYM @ [SPACE x4] - / ,
row5 = [[0,1], [1,1], [2,1], [3,4], [7,1], [8,1], [9,1]];   // [start col, width in units]

// ---------------------------------------------------------------- PCB
pcb_x0 = wall_thickness + 0.8;  pcb_x1 = device_width - wall_thickness - 0.8;
pcb_y0 = wall_thickness + 1.8;  pcb_y1 = device_height - wall_thickness - 1.8;
pcb_notch = 8.0;                         // square corner notches for case screw bosses
pcb_holes = [[30, 8], [78, 8], [5.8, 95], [device_width - 5.8, 95]];  // M2, front-shell standoffs
pcb_hole_d = 2.2;

// ---------------------------------------------------------------- battery (1S LiPo 105080 5000 mAh)
batt_w = 50; batt_l = 80;               // footprint
batt_clear = 1.0;                       // per side (nominal, used in docs)
holder_wall = 0.8;                      // battery_holder side wall
holder_gap = 0.3;                       // pouch -> holder wall, per side
holder_fit = 0.25;                      // holder -> rib pocket, per side
holder_outer = [batt_w + 2 * (holder_gap + holder_wall), batt_l + 2 * (holder_gap + holder_wall)];
rib_pocket = holder_outer + [2 * holder_fit, 2 * holder_fit];
batt_cx = device_width / 2;  batt_cy = 70;

// ---------------------------------------------------------------- module & connectors
module_xy = [pcb_x0, 20];  module_size = [25.5, 18.0, 3.1];   // antenna towards the left edge
usbc_w = 8.94; usbc_h = 3.26; usbc_l = 7.35;                  // mid-mount receptacle body
usbc_open = [9.8, 3.9]; usbc_r = 1.6;
usbc_z = pcb_z0 - usbc_h / 2;                                 // centre on PCB bottom side
button_y = 120;  button_open = [4.5, 2.8];                    // side power/lock button, right wall
led_xy = [[33, 12], [75, 12]];  led_d = 1.8;                  // charge / unlocked indicators

// ---------------------------------------------------------------- fasteners
// 6 mm from the outer edges: clears the display (top) and bottom key row
case_screw_pos = [[6, 6], [device_width - 6, 6], [6, device_height - 6], [device_width - 6, device_height - 6]];
boss_d = 6.2;
insert_m25_d = 3.6;  insert_m25_l = 5.0;     // M2.5 heat-set insert (front shell)
screw_m25_clear = 2.9;  screw_head_d = 5.2;  screw_head_h = 2.0;
standoff_d = 4.6;  insert_m2_d = 3.2;  insert_m2_l = 3.0;

// ---------------------------------------------------------------- helpers
module rrect(w, h, r) { offset(r) offset(-r) square([w, h]); }
module rrect_c(w, h, r) { translate([-w / 2, -h / 2]) rrect(w, h, r); }

// Rounded box with chamfered front/back edges.
module body_shell_solid(z0, z1) {
    c = edge_chamfer;
    hull() {
        translate([0, 0, max(z0, c)])       linear_extrude(max(0.01, min(z1, device_depth - c) - max(z0, c))) rrect(device_width, device_height, corner_radius);
        if (z0 < c) translate([c, c, z0])   linear_extrude(0.01) rrect(device_width - 2 * c, device_height - 2 * c, corner_radius - c);
        if (z1 > device_depth - c) translate([c, c, z1 - 0.01]) linear_extrude(0.01) rrect(device_width - 2 * c, device_height - 2 * c, corner_radius - c);
    }
}

module cavity(z0, z1) {
    translate([wall_thickness, wall_thickness, z0])
        linear_extrude(z1 - z0) rrect(device_width - 2 * wall_thickness, device_height - 2 * wall_thickness, corner_radius - wall_thickness);
}

// All keycap rectangles [cx, cy, w, h] (main block + navigation cluster).
function main_keys() = concat(
    [for (r = [0:3]) for (c = [0:cols - 1]) [col_cx(c), row_cy(r), key_w, key_h]],
    [for (k = row5) [col_cx(k[0]) + (k[1] - 1) * key_pitch_x / 2, row_cy(4), key_w + (k[1] - 1) * key_pitch_x, key_h]]);
function nav_keys() = [
    [device_width / 2, nav_cy + nav_pitch, nav_key[0], nav_key[1]],   // UP
    [device_width / 2, nav_cy - nav_pitch, nav_key[0], nav_key[1]],   // DOWN
    [device_width / 2 - nav_pitch, nav_cy, nav_key[0], nav_key[1]],   // LEFT
    [device_width / 2 + nav_pitch, nav_cy, nav_key[0], nav_key[1]],   // RIGHT
    [device_width / 2, nav_cy, nav_key[0], nav_key[1]],               // OK
    [col_cx(0) + 5, nav_cy, nav_side_key[0], nav_side_key[1]],        // ESC
    [col_cx(2) + 3, nav_cy, nav_side_key[0], nav_side_key[1]],        // MENU
    [col_cx(9) - 5, nav_cy, nav_side_key[0], nav_side_key[1]]];       // LOCK
function all_keys() = concat(main_keys(), nav_keys());

// Display retainer locating posts (on the skin) / holes (in the retainer)
function retainer_posts() = [[disp_x0 - 1.5, disp_y0 + 12], [disp_x0 - 1.5, disp_y0 + disp_h - 12],
                             [disp_x0 + disp_w + 1.5, disp_y0 + 12], [disp_x0 + disp_w + 1.5, disp_y0 + disp_h - 12]];
// Everything that pierces the region between PCB top and skin (for clearance cuts)
function vertical_obstacles() = concat([for (p = case_screw_pos) [p[0], p[1], boss_d / 2]],
                                       [for (h = pcb_holes) [h[0], h[1], standoff_d / 2]]);
