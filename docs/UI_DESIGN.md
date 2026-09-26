# CryptPass — UI Design

All screenshots below are **real renders of the firmware UI code** produced
by the host simulator (`tools/simulator/scripts/tour.sim`) — the same C code
that runs on the ESP32-S3, drawing into the 480×320 RGB565 frame buffer.

## 1. Principles

1. **Keypad only.** Every function is reachable with the D-pad + OK/ESC; the
   QWERTY block is for typing. No touch.
2. **Type to search.** Typing any character on the main menu or any list
   jumps straight into search.
3. **Secrets hidden by default.** Passwords show as `••••`; revealing is an
   explicit action and auto-hides after 15 s (configurable 15/30/60 s).
4. **Always show how to get out.** The bottom hint bar lists the keys valid on
   the current screen.
5. **Visible security state.** Lock icon in the status bar, a hardware
   "unlocked" LED, anti-phishing phrase after unlock, "DEVELOPMENT UNIT" banner
   on non-production devices.
6. **Readable at arm's length.** Body text 10×20 px (≈ 3 mm tall on the 3.5"
   panel), passwords 14×28 px, grouped in blocks of four and colour-coded by
   character class (UPPER white, lower grey, digits blue, symbols amber).

## 2. Layout

```
┌───────────────────────────────────────────────┐ 0
│ 🔓 Title                        🔌 [▮▮▮ ] 76% │ status bar 24 px (lock, title, USB, clipboard, battery)
├───────────────────────────────────────────────┤ 24
│                                               │
│               content 274 px                  │ lists: 30 px rows (≈ 9 visible)
│                                               │
├───────────────────────────────────────────────┤ 298
│ OK Open  MENU Actions  ESC Back               │ hint bar 22 px
└───────────────────────────────────────────────┘ 320
```

Fonts: DejaVu Sans Mono derivatives (4-bit anti-aliased), 8×16 / 10×20 / 14×28.
Theme: dark (#101418 background, #2F81F7 accent), chosen for reduced glare
and so the display does not light up a dark room.

## 3. Navigation map

```
BOOT ──► (no vault) SETUP: welcome → master password → repeat → [create] ──┐
   └───► LOCK: master password or PIN ──[unlock]──────────────────────────► MAIN
MAIN
 ├─ Search            (type-to-filter list → ENTRY)
 ├─ All entries       (list → ENTRY; MENU: new entry)
 ├─ Favorites
 ├─ Groups            (folders → subfolders → entries; MENU: new entry/subgroup, rename, delete)
 ├─ Password generator
 ├─ Settings          (auto-lock, brightness, key click, reveal timeout, PIN, anti-phishing phrase,
 │                     date/time, cipher, Wi-Fi OFF, Bluetooth OFF)
 ├─ Database          (stats, change master password, rename, verify, restore previous version,
 │                     export/import, erase)
 ├─ USB transfer mode (export / import / firmware — each confirmed on the device)
 ├─ Device information
 ├─ Battery
 └─ Lock
ENTRY ─► FIELD (large view) | EDIT ─► generator (pick) / notes editor / group picker
```

## 4. Global keys

| Key | Action |
|---|---|
| `LOCK` key, `FN`+`ESC`, side button (short) | Lock immediately (when locked: display off) |
| Side button (hold 2 s) | Power menu: Lock now / Power off (ship mode) / Cancel |
| `ESC` | Back / cancel / clear search |
| `OK` (D-pad centre), `ENTER` | Select / confirm (`ENTER` = new line in notes) |
| `▲ ▼` | Move; `FN`+`▲/▼` = page up/down; `FN`+`◀/▶` = home/end |
| `◀ ▶` | Cursor in text fields; change values in settings/generator |
| `MENU` | Context actions (always lists everything the screen can do) |
| `SYM` | Symbol / accented-letter picker |
| `DEL` | Backspace; `FN`+`DEL` clears the field |
| `SHIFT` | Tap = next letter upper-case; double-tap = caps lock; or hold as a chord |
| `FN` | Tap/hold for the symbols printed on the key fronts (`FN`+`1` = `!` …) |

Entry screen shortcuts: `S` show/hide secrets, `U` copy username, `P` copy
password, `C` copy selected field, `E` edit, `F` toggle favorite, `M` move,
`DEL` delete, `OK` large view.

"Copy" puts the value in the **device-internal clipboard** (cleared after
30 s, on lock, and on power-off). It can be pasted into another field on the
device (Edit → MENU → Paste). A standalone device cannot write to a computer's
clipboard; typing into a computer via USB HID is **not implemented** in this
firmware (listed but disabled in the entry actions menu).

## 5. Screens

### Boot / first run
| | |
|---|---|
| ![boot](images/ui/01_boot.png) | ![welcome](images/ui/02_welcome.png) |
| Boot splash (700 ms, any key skips) | First run; `R` restores a backup over USB |
| ![master](images/ui/03_master_password.png) | ![main](images/ui/04_main.png) |
| Master password with live strength estimate (`MENU` reveals) | Main menu right after creation |

Master password rules: ≥ 10 characters and ≥ 35 bits estimated; 35–50 bits
asks for explicit confirmation ("Weak master password … Use anyway?").

### Main menu and anti-phishing phrase
![main with phrase](images/ui/18_main_phrase.png)

The phrase is stored inside the encrypted vault; a counterfeit or tampered
device cannot display it. Users are told: *if your phrase is missing after
unlocking, stop and change your master password from a trusted device.*

### Entry lists
| | |
|---|---|
| ![all](images/ui/19_all_entries.png) | ![search](images/ui/10_search.png) |
| All entries (★ = favorite, username right) | Search: live, case-insensitive over title / username / URL / tags |
| ![groups](images/ui/11_groups.png) | ![favorites](images/ui/20_favorites.png) |
| Groups with entry counts | Favorites |

### Entry
| | |
|---|---|
| ![entry](images/ui/07_entry.png) | ![revealed](images/ui/08_entry_revealed.png) |
| Entry (password hidden) | `S`: secrets shown with a countdown |
| ![large](images/ui/09_password_large.png) | ![edit](images/ui/06_edit.png) |
| Large grouped password view for manual typing (auto-closes) | Editor: fields, Save/Cancel; `MENU` → generate / show / paste |

### Generator
![generator](images/ui/05_generator.png)

Length 8–64 (`◀ ▶`, `FN`+`▲▼` ±8), four classes, exclude look-alikes
(`0 O 1 l I | ' " \``), entropy shown. Every selected class is guaranteed to
appear; the distribution stays uniform over valid passwords (whole-candidate
rejection).

### Settings, database, device
| | |
|---|---|
| ![settings](images/ui/12_settings.png) | ![db](images/ui/13_database.png) |
| Settings (Wi-Fi/Bluetooth permanently OFF in this build) | Database management |
| ![info](images/ui/14_device_info.png) | ![battery](images/ui/15_battery.png) |
| Device information with live eFuse security state | Battery |

### Lock, USB, power
| | |
|---|---|
| ![locked](images/ui/16_locked.png) | ![wrong](images/ui/17_wrong_password.png) |
| Lock screen | Wrong password and failure counter; lockout countdown after 5 failures |
| ![usb](images/ui/21_usb_mode.png) | ![power](images/ui/22_power_menu.png) |
| USB transfer mode (host requests appear as confirmations) | Power menu (hold side button) |

## 6. Timing behaviour

| Event | Default |
|---|---|
| Dim backlight to 20 % | 30 s idle (unlocked) |
| Auto-lock | 5 min (30 s / 1 min / 5 min / 10 min / Never) |
| Display off + deep sleep | 30 s after lock with no input |
| Secret reveal | 15 s (15 / 30 / 60 s) |
| Clipboard | 30 s |
| Toast messages | 2.5 s |
| Key auto-repeat (arrows, DEL) | 400 ms delay, 60 ms rate |

## 7. Accessibility and localisation notes

- High-contrast theme; no information conveyed by colour alone (labels accompany colours).
- Key click on by default (audible feedback), can be disabled.
- Font covers ASCII + Latin-1 + a few symbols; other scripts render as `?`
  (entries still round-trip unchanged). A CJK/Devanagari font would need a
  larger font asset (≈ 1–3 MB) — future work.
