/*
 * Raspberry Pi input layer (rpi/src/input.c) on the host: serial-terminal
 * decoding and the TCA8418 keypad path against a simulated controller.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "../../rpi/src/input.c"

#include "cptest.h"

/* ---- captured keys ---- */
static cp_key_t got[64];
static int ngot;

void rpi_post_key(uint8_t code, uint32_t ch, bool repeat)
{
    if (ngot < 64) {
        got[ngot].code = code;
        got[ngot].ch = ch;
        got[ngot].repeat = repeat;
        ngot++;
    }
}

/* ---- simulated TCA8418 on the I2C bus (MOCKED hardware) ---- */
static bool tca_present = true;
static uint8_t tca_regs[256];
static uint8_t tca_fifo[16];
static int tca_n;

int i2c_write(uint8_t addr, const uint8_t *buf, size_t n)
{
    if (addr != TCA_ADDR || !tca_present) return -1;
    if (n == 2) tca_regs[buf[0]] = buf[1];
    return 0;
}

int i2c_write_read(uint8_t addr, const uint8_t *w, size_t wn, uint8_t *r, size_t rn)
{
    if (addr != TCA_ADDR || !tca_present || wn != 1 || rn != 1) return -1;
    if (w[0] == REG_KEY_LCK_EC) {
        r[0] = (uint8_t)tca_n;
    } else if (w[0] == REG_KEY_EVENT_A) {
        r[0] = tca_n ? tca_fifo[0] : 0;
        if (tca_n) memmove(tca_fifo, tca_fifo + 1, (size_t)--tca_n);
    } else {
        r[0] = tca_regs[w[0]];
    }
    return 0;
}

static void tca_event(uint8_t pk, bool press)
{
    tca_fifo[tca_n++] = (uint8_t)((pk + 1) | (press ? 0x80 : 0));
}

static void feed(const char *s, uint32_t *t)
{
    for (; *s; s++) term_input_byte((uint8_t)*s, (*t)++);
}

static void t_terminal(void)
{
    uint32_t t = 1000;
    ngot = 0;
    feed("ab\r\t\x7f", &t);
    CHECK_EQ(ngot, 5);
    CHECK(got[0].code == K_CHAR && got[0].ch == 'a');
    CHECK(got[1].code == K_CHAR && got[1].ch == 'b');
    CHECK_EQ(got[2].code, K_ENTER);
    CHECK_EQ(got[3].code, K_OK);
    CHECK_EQ(got[4].code, K_DEL);

    ngot = 0;
    feed("\x1b[A\x1b[B\x1b[C\x1b[D\x1b[5~\x1b[6~\x1b[H\x1b[4~\x1bOP\x1b[13~\x1b[3~", &t);
    static const uint8_t want[] = {K_UP, K_DOWN, K_RIGHT, K_LEFT, K_PGUP, K_PGDN, K_HOME, K_END, K_MENU, K_LOCK, K_CLEAR};
    CHECK_EQ(ngot, (int)sizeof(want));
    for (int i = 0; i < ngot && i < (int)sizeof(want); i++) CHECK_EQ(got[i].code, want[i]);

    /* lone ESC: recognised after the timeout, or when a non-sequence byte follows */
    ngot = 0;
    term_input_byte(0x1b, t);
    term_input_poll(t + 10);
    CHECK_EQ(ngot, 0);
    term_input_poll(t + ESC_TIMEOUT_MS);
    CHECK_EQ(ngot, 1);
    CHECK_EQ(got[0].code, K_ESC);
    t += 100;
    ngot = 0;
    feed("\x1by", &t);
    CHECK_EQ(ngot, 2);
    CHECK_EQ(got[0].code, K_ESC);
    CHECK(got[1].code == K_CHAR && got[1].ch == 'y');

    /* control shortcuts */
    ngot = 0;
    feed("\x05\x0b\x0c\x15\x10\x18", &t);
    static const uint8_t ctl[] = {K_MENU, K_SYM, K_LOCK, K_CLEAR, K_POWER, K_POWER_HOLD};
    CHECK_EQ(ngot, 6);
    for (int i = 0; i < ngot && i < 6; i++) CHECK_EQ(got[i].code, ctl[i]);

    /* UTF-8 text, broken sequences dropped, CR LF counted once */
    ngot = 0;
    feed("\xc3\xa9\xe2\x82\xac\xc3x\r\n", &t);
    CHECK_EQ(ngot, 4);
    CHECK(got[0].code == K_CHAR && got[0].ch == 0xE9);
    CHECK(got[1].code == K_CHAR && got[1].ch == 0x20AC);
    CHECK(got[2].code == K_CHAR && got[2].ch == 'x');
    CHECK_EQ(got[3].code, K_ENTER);

    /* unknown escape sequences are ignored, not typed */
    ngot = 0;
    feed("\x1b[99~\x1b[Z", &t);
    CHECK_EQ(ngot, 0);
}

static void t_keypad(void)
{
    tca_present = false;
    CHECK(!keypad_init()); /* absent controller: reported, no keys */
    tca_present = true;
    CHECK(keypad_init());
    CHECK_EQ(tca_regs[REG_KP_GPIO1], 0x3F);
    CHECK_EQ(tca_regs[REG_KP_GPIO2], 0xFF);
    CHECK_EQ(tca_regs[REG_KP_GPIO3], 0x03);
    CHECK_EQ(tca_regs[REG_CFG], 0x11);

    uint32_t now = 10000;
    /* find the physical keys for 'a' and the D-pad OK through the shared keymap labels */
    int pk_a = -1, pk_ok = -1;
    for (int pk = 0; pk < CP_PK_COUNT; pk++) {
        const char *l = cp_keymap_label((uint8_t)pk);
        if (l && !strcmp(l, "A")) pk_a = pk;
        if (l && !strcmp(l, "OK")) pk_ok = pk;
    }
    CHECK(pk_a >= 0 && pk_ok >= 0);
    if (pk_a < 0 || pk_ok < 0) return;

    ngot = 0;
    tca_event((uint8_t)pk_a, true);
    tca_event((uint8_t)pk_a, false);
    keypad_poll(now += 20);
    CHECK_EQ(ngot, 1);
    CHECK(got[0].code == K_CHAR && got[0].ch == 'a');

    /* chorded SHIFT: hold SHIFT, press a -> 'A' */
    ngot = 0;
    tca_event(CP_PK_SHIFT, true);
    tca_event((uint8_t)pk_a, true);
    tca_event((uint8_t)pk_a, false);
    tca_event(CP_PK_SHIFT, false);
    keypad_poll(now += 20);
    CHECK_EQ(ngot, 1);
    CHECK(got[0].code == K_CHAR && got[0].ch == 'A');

    /* sticky SHIFT: tap SHIFT, then a -> 'A', next a -> 'a' */
    ngot = 0;
    tca_event(CP_PK_SHIFT, true);
    tca_event(CP_PK_SHIFT, false);
    keypad_poll(now += 20);
    tca_event((uint8_t)pk_a, true);
    tca_event((uint8_t)pk_a, false);
    tca_event((uint8_t)pk_a, true);
    tca_event((uint8_t)pk_a, false);
    keypad_poll(now += 20);
    CHECK_EQ(ngot, 2);
    CHECK(got[0].ch == 'A' && got[1].ch == 'a');

    ngot = 0;
    tca_event((uint8_t)pk_ok, true);
    tca_event((uint8_t)pk_ok, false);
    keypad_poll(now += 20);
    CHECK_EQ(ngot, 1);
    CHECK_EQ(got[0].code, K_OK);

    /* key repeat on held arrow keys */
    int pk_down = -1;
    for (int pk = 0; pk < CP_PK_COUNT; pk++) {
        cp_keymap_t m;
        cp_key_t k;
        cp_keymap_init(&m);
        if (cp_keymap_press(&m, (uint8_t)pk, false, false, 0, &k) && k.code == K_DOWN) pk_down = pk;
    }
    CHECK(pk_down >= 0);
    if (pk_down < 0) return;
    ngot = 0;
    tca_event((uint8_t)pk_down, true);
    keypad_poll(now += 20);
    keypad_poll(now += 200);
    CHECK_EQ(ngot, 1);
    keypad_poll(now += REPEAT_DELAY_MS);
    keypad_poll(now += REPEAT_RATE_MS);
    CHECK_EQ(ngot, 3);
    CHECK(got[1].repeat && got[1].code == K_DOWN);
    tca_event((uint8_t)pk_down, false);
    keypad_poll(now += 20);
    keypad_poll(now += 500);
    CHECK_EQ(ngot, 3);
}

int main(void)
{
    RUN(t_terminal);
    RUN(t_keypad);
    DONE();
}
