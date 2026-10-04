/*
 * Input sources:
 *  - serial terminal (PL011): VT100/ANSI key decoding, UTF-8 text
 *  - CryptPass 55-key keypad: TCA8418 over I2C, same matrix and keymap as the
 *    handheld (cp_keymap_press), chorded or sticky SHIFT/FN, key repeat
 *  - optional MAX17048 fuel gauge (battery status in the status bar)
 * SPDX-License-Identifier: Apache-2.0
 */
#include <string.h>

#include "cp/keys.h"
#include "rpi.h"

/* --------------------------------------------------------------- terminal */
/*
 * Terminal key bindings (docs/RASPBERRY_PI.md §5):
 *   arrows, PgUp/PgDn, Home/End     navigation
 *   Enter                           ENTER        Tab      OK
 *   Esc (alone)                     ESC          Backspace DEL
 *   F1 / Ctrl-E                     MENU         F2 / Ctrl-K  SYM
 *   F3 / Ctrl-L                     LOCK         Delete / Ctrl-U  CLEAR
 *   F4 / Ctrl-P                     POWER        F5 / Ctrl-X  POWER_HOLD
 */
#define ESC_TIMEOUT_MS 60

static uint8_t s_seq[8];
static int s_seq_len;
static uint32_t s_seq_t;
static uint8_t s_utf[4];
static int s_utf_len, s_utf_need;

static void key(uint8_t code)
{
    rpi_post_key(code, 0, false);
}

static void seq_finish(void)
{
    /* s_seq holds the bytes after ESC */
    const char *s = (const char *)s_seq;
    int n = s_seq_len;
    s_seq_len = 0;
    if (n == 0) {
        key(K_ESC);
        return;
    }
    char last = s[n - 1];
    if (s[0] == '[' || s[0] == 'O') {
        if (n == 2) {
            switch (last) {
            case 'A': key(K_UP); return;
            case 'B': key(K_DOWN); return;
            case 'C': key(K_RIGHT); return;
            case 'D': key(K_LEFT); return;
            case 'H': key(K_HOME); return;
            case 'F': key(K_END); return;
            case 'P': key(K_MENU); return;       /* F1 */
            case 'Q': key(K_SYM); return;        /* F2 */
            case 'R': key(K_LOCK); return;       /* F3 */
            case 'S': key(K_POWER); return;      /* F4 */
            default: break;
            }
        }
        if (last == '~' && s[0] == '[') {
            int num = 0;
            for (int i = 1; i < n - 1 && s[i] >= '0' && s[i] <= '9'; i++) num = num * 10 + (s[i] - '0');
            switch (num) {
            case 1: case 7: key(K_HOME); return;
            case 4: case 8: key(K_END); return;
            case 3: key(K_CLEAR); return;
            case 5: key(K_PGUP); return;
            case 6: key(K_PGDN); return;
            case 11: key(K_MENU); return;
            case 12: key(K_SYM); return;
            case 13: key(K_LOCK); return;
            case 14: key(K_POWER); return;
            case 15: key(K_POWER_HOLD); return;
            default: return;
            }
        }
    }
    /* unknown sequence: ignored */
}

void term_input_poll(uint32_t now_ms)
{
    if (s_seq_t && now_ms - s_seq_t >= ESC_TIMEOUT_MS) {
        s_seq_t = 0;
        seq_finish();
    }
}

void term_input_byte(uint8_t b, uint32_t now_ms)
{
    if (s_seq_t) { /* inside an escape sequence */
        if (s_seq_len == 0 && b != '[' && b != 'O') {
            s_seq_t = 0;
            seq_finish(); /* lone ESC, then process b normally */
        } else {
            if (s_seq_len < (int)sizeof(s_seq)) s_seq[s_seq_len++] = b;
            bool final = s_seq_len >= 2 && ((b >= 'A' && b <= 'Z') || b == '~' || (b >= 'a' && b <= 'z'));
            if (final || s_seq_len >= (int)sizeof(s_seq)) {
                s_seq_t = 0;
                seq_finish();
            }
            return;
        }
    }
    if (b == 0x1B) {
        s_seq_len = 0;
        s_seq_t = now_ms ? now_ms : 1;
        return;
    }
    if (s_utf_need) {
        if ((b & 0xC0) == 0x80) {
            s_utf[s_utf_len++] = b;
            if (s_utf_len == s_utf_need) {
                uint32_t cp = s_utf_need == 2 ? ((s_utf[0] & 0x1Fu) << 6) | (s_utf[1] & 0x3Fu)
                              : s_utf_need == 3
                                  ? ((s_utf[0] & 0x0Fu) << 12) | ((s_utf[1] & 0x3Fu) << 6) | (s_utf[2] & 0x3Fu)
                                  : '?';
                s_utf_need = 0;
                rpi_post_key(K_CHAR, cp, false);
            }
            return;
        }
        s_utf_need = 0; /* broken sequence: drop it */
    }
    if (b >= 0xC0 && b < 0xF8) {
        s_utf[0] = b;
        s_utf_len = 1;
        s_utf_need = b < 0xE0 ? 2 : b < 0xF0 ? 3 : 4;
        return;
    }
    switch (b) {
    case '\r': key(K_ENTER); return;
    case '\n': return; /* CR LF from some terminals: CR already handled */
    case '\t': key(K_OK); return;
    case 0x7F: case 0x08: key(K_DEL); return;
    case 0x05: key(K_MENU); return;       /* Ctrl-E */
    case 0x0B: key(K_SYM); return;        /* Ctrl-K */
    case 0x0C: key(K_LOCK); return;       /* Ctrl-L */
    case 0x15: key(K_CLEAR); return;      /* Ctrl-U */
    case 0x10: key(K_POWER); return;      /* Ctrl-P */
    case 0x18: key(K_POWER_HOLD); return; /* Ctrl-X */
    default: break;
    }
    if (b >= 0x20 && b < 0x7F) rpi_post_key(K_CHAR, b, false);
}

/* ----------------------------------------------------------------- keypad */

#define TCA_ADDR 0x34
#define REG_CFG 0x01
#define REG_INT_STAT 0x02
#define REG_KEY_LCK_EC 0x03
#define REG_KEY_EVENT_A 0x04
#define REG_KP_GPIO1 0x1D
#define REG_KP_GPIO2 0x1E
#define REG_KP_GPIO3 0x1F
#define REPEAT_DELAY_MS 400
#define REPEAT_RATE_MS 60

static bool s_kp;
static cp_keymap_t s_km;
static bool s_held[CP_PK_COUNT], s_mod_used[CP_PK_COUNT];
static cp_key_t s_rep;
static int s_rep_pk = -1;
static uint32_t s_rep_next, s_kp_last;

static int reg_w(uint8_t r, uint8_t v)
{
    uint8_t b[2] = {r, v};
    return i2c_write(TCA_ADDR, b, 2);
}

static int reg_r(uint8_t r, uint8_t *v)
{
    return i2c_write_read(TCA_ADDR, &r, 1, v, 1);
}

static bool repeatable(uint8_t code)
{
    return code == K_UP || code == K_DOWN || code == K_LEFT || code == K_RIGHT || code == K_DEL ||
           code == K_PGUP || code == K_PGDN;
}

bool keypad_init(void)
{
    cp_keymap_init(&s_km);
    uint8_t v;
    if (reg_r(REG_CFG, &v)) return false;
    if (reg_w(REG_KP_GPIO1, 0x3F) || reg_w(REG_KP_GPIO2, 0xFF) || reg_w(REG_KP_GPIO3, 0x03) ||
        reg_w(REG_CFG, 0x11) || reg_w(REG_INT_STAT, 0x1F))
        return false;
    s_kp = true;
    return true;
}

void keypad_poll(uint32_t now)
{
    if (!s_kp || now - s_kp_last < 10) return;
    s_kp_last = now;
    uint8_t cnt;
    if (reg_r(REG_KEY_LCK_EC, &cnt)) return;
    for (int i = 0; i < (cnt & 0x0F); i++) {
        uint8_t ev;
        if (reg_r(REG_KEY_EVENT_A, &ev) || ev == 0) break;
        bool press = ev & 0x80;
        int code = ev & 0x7F;
        if (code < 1 || code > CP_PK_COUNT) continue;
        uint8_t pk = (uint8_t)(code - 1);
        bool is_mod = pk == CP_PK_SHIFT || pk == CP_PK_FN;
        s_held[pk] = press;
        if (is_mod) {
            if (press) {
                s_mod_used[pk] = false;
            } else if (!s_mod_used[pk]) {
                cp_key_t dummy;
                cp_keymap_press(&s_km, pk, false, false, now, &dummy); /* tap = sticky toggle */
            }
            continue;
        }
        if (!press) {
            if (pk == s_rep_pk) s_rep_pk = -1;
            continue;
        }
        if (s_held[CP_PK_SHIFT]) s_mod_used[CP_PK_SHIFT] = true;
        if (s_held[CP_PK_FN]) s_mod_used[CP_PK_FN] = true;
        cp_key_t k;
        if (cp_keymap_press(&s_km, pk, s_held[CP_PK_SHIFT], s_held[CP_PK_FN], now, &k)) {
            rpi_post_key(k.code, k.ch, false);
            if (repeatable(k.code)) {
                s_rep = k;
                s_rep_pk = pk;
                s_rep_next = now + REPEAT_DELAY_MS;
            }
        }
    }
    reg_w(REG_INT_STAT, 0x01);
    if (s_rep_pk >= 0 && (int32_t)(now - s_rep_next) >= 0) {
        rpi_post_key(s_rep.code, s_rep.ch, true);
        s_rep_next = now + REPEAT_RATE_MS;
    }
}

/* ------------------------------------------------------------------ gauge */

#define GAUGE_ADDR 0x36
static bool s_gauge;

static int gauge_reg(uint8_t r, uint16_t *v)
{
    uint8_t b[2];
    if (i2c_write_read(GAUGE_ADDR, &r, 1, b, 2)) return -1;
    *v = (uint16_t)((b[0] << 8) | b[1]);
    return 0;
}

bool gauge_init(void)
{
    uint16_t ver;
    s_gauge = gauge_reg(0x08, &ver) == 0 && (ver & 0xFFF0) == 0x0010; /* MAX1704x VERSION = 0x001x */
    return s_gauge;
}

bool gauge_read(uint16_t *mv, uint8_t *soc, int16_t *rate)
{
    uint16_t vcell, s, crate;
    if (!s_gauge || gauge_reg(0x02, &vcell) || gauge_reg(0x04, &s)) return false;
    *mv = (uint16_t)((uint32_t)vcell * 78125u / 1000000u); /* 78.125 uV / LSB */
    *soc = (uint8_t)((s >> 8) > 100 ? 100 : (s >> 8));
    *rate = gauge_reg(0x16, &crate) == 0 ? (int16_t)((int16_t)crate * 208 / 1000) : 0; /* 0.208 %/h */
    return true;
}
