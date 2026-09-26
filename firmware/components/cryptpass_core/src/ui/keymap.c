/*
 * SPDX-License-Identifier: Apache-2.0
 */
#include <string.h>

#include "cp/keys.h"

/* Base layer: printable characters (0 = special, see SPECIAL[]). */
static const char BASE[CP_PK_COUNT] = {
    '1', '2', '3', '4', '5', '6', '7', '8', '9', '0',  /* R0 */
    'q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p',  /* R1 */
    'a', 's', 'd', 'f', 'g', 'h', 'j', 'k', 'l', 0,    /* R2: DEL */
    0,   'z', 'x', 'c', 'v', 'b', 'n', 'm', '.', 0,    /* R3: SHIFT .. ENTER */
    0,   0,   '@', ' ', '-', '/', ',', 0,   0,   0,    /* R4: FN SYM @ SPACE - / , */
    0,   0,   0,   0,   0,   0,   0,   0,   0,   0,    /* R5: nav */
};

/* FN layer (symbols printed on the key fronts). */
static const char FNL[CP_PK_COUNT] = {
    '!', '@', '#', '$', '%', '^', '&', '*', '(', ')',
    '~', '`', '{', '}', '[', ']', '<', '>', '|', '\\',
    '+', '=', '_', ';', ':', '\'', '"', '?', '/', 0,
    0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
    0,   0,   '#', ' ', '_', '\\', ';', 0,  0,   0,
    0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
};

static const char *const LABELS[CP_PK_COUNT] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0",
    "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P",
    "A", "S", "D", "F", "G", "H", "J", "K", "L", "DEL",
    "SHIFT", "Z", "X", "C", "V", "B", "N", "M", ".", "ENTER",
    "FN", "SYM", "@", "SPACE", "-", "/", ",", "", "", "",
    "ESC", "MENU", "UP", "DOWN", "LEFT", "RIGHT", "OK", "LOCK", "", "",
};

const char *cp_keymap_label(uint8_t pk)
{
    return pk < CP_PK_COUNT ? LABELS[pk] : "";
}

void cp_keymap_init(cp_keymap_t *m)
{
    memset(m, 0, sizeof(*m));
}

#define DOUBLE_TAP_MS 400u

bool cp_keymap_press(cp_keymap_t *m, uint8_t pk, bool shift_held, bool fn_held, uint32_t now, cp_key_t *out)
{
    memset(out, 0, sizeof(*out));
    if (pk >= CP_PK_COUNT) return false;
    if (pk == CP_PK_SHIFT) {
        if (m->shift_lock) m->shift_lock = m->shift_once = false;
        else if (m->shift_once && now - m->last_shift_ms < DOUBLE_TAP_MS) m->shift_lock = true, m->shift_once = false;
        else m->shift_once = !m->shift_once;
        m->last_shift_ms = now;
        return false;
    }
    if (pk == CP_PK_FN) {
        if (m->fn_lock) m->fn_lock = m->fn_once = false;
        else if (m->fn_once && now - m->last_fn_ms < DOUBLE_TAP_MS) m->fn_lock = true, m->fn_once = false;
        else m->fn_once = !m->fn_once;
        m->last_fn_ms = now;
        return false;
    }
    bool shift = shift_held || m->shift_once || m->shift_lock;
    bool fn = fn_held || m->fn_once || m->fn_lock;
    m->shift_once = false;
    m->fn_once = false;

    switch (pk) {
    case 29: out->code = fn ? K_CLEAR : K_DEL; return true;
    case 39: out->code = K_ENTER; return true;
    case 41: out->code = K_SYM; return true;
    case 50: out->code = fn ? K_LOCK : K_ESC; return true;
    case 51: out->code = K_MENU; return true;
    case 52: out->code = fn ? K_PGUP : K_UP; return true;
    case 53: out->code = fn ? K_PGDN : K_DOWN; return true;
    case 54: out->code = fn ? K_HOME : K_LEFT; return true;
    case 55: out->code = fn ? K_END : K_RIGHT; return true;
    case 56: out->code = K_OK; return true;
    case 57: out->code = K_LOCK; return true;
    default: break;
    }
    char c = fn && FNL[pk] ? FNL[pk] : BASE[pk];
    if (!c) return false;
    if (shift && c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    out->code = K_CHAR;
    out->ch = (uint32_t)(unsigned char)c;
    return true;
}
