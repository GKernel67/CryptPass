/*
 * Logical key events and the physical keypad map (HARDWARE.md §4.5).
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include "cp/cp.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    K_NONE = 0,
    K_CHAR,      /* printable character in .ch (Unicode code point) */
    K_UP, K_DOWN, K_LEFT, K_RIGHT,
    K_OK,        /* D-pad centre */
    K_ENTER,     /* keyboard Enter */
    K_ESC,
    K_MENU,
    K_LOCK,
    K_DEL,       /* backspace */
    K_CLEAR,     /* FN+DEL: clear field */
    K_SYM,       /* symbol picker */
    K_PGUP, K_PGDN, K_HOME, K_END,
    K_POWER,     /* side button short press */
    K_POWER_HOLD,/* side button held 2 s */
} cp_keycode_t;

typedef struct {
    uint8_t code;  /* cp_keycode_t */
    uint32_t ch;   /* for K_CHAR */
    bool repeat;
} cp_key_t;

/* Physical key numbers: row * 10 + col of the 6x10 matrix (0..59). */
#define CP_PK_SHIFT 30
#define CP_PK_FN 40
#define CP_PK_COUNT 60

typedef struct {
    bool shift_once, shift_lock, fn_once, fn_lock;
    uint32_t last_shift_ms, last_fn_ms;
} cp_keymap_t;

void cp_keymap_init(cp_keymap_t *m);
/* Translate a physical key press. Returns true and fills *out if a logical
 * key results (modifier presses return false). Chorded use (holding SHIFT)
 * and BlackBerry-style sticky use (tap SHIFT, then key; double-tap = lock) are
 * both supported: `held_mods` carries modifiers currently held down. */
bool cp_keymap_press(cp_keymap_t *m, uint8_t pk, bool shift_held, bool fn_held, uint32_t now_ms, cp_key_t *out);
/* Label printed on a key (for docs/tests). */
const char *cp_keymap_label(uint8_t pk);

#ifdef __cplusplus
}
#endif
