/*
 * Boot, first-run setup, lock screen, power menu.
 * SPDX-License-Identifier: Apache-2.0
 */
#include <stdio.h>
#include <string.h>

#include "cp/lockpolicy.h"
#include "cp/pwgen.h"
#include "cp/quickunlock.h"
#include "cp/secmem.h"
#include "ui_int.h"

#define MIN_MASTER_LEN 10
#define MIN_MASTER_BITS 35
#define WARN_MASTER_BITS 50

/* ==================================================================== BOOT */

static uint32_t boot_at;

static void boot_next(void)
{
    ui_replace(G.ses.state == CP_SES_NO_VAULT ? &SCR_SETUP : &SCR_LOCK);
}

static void boot_enter(void)
{
    boot_at = G.now;
}

static void boot_render(void)
{
    ui_title("CryptPass");
    gfx_icon(ICON_LOCK, CP_LCD_W / 2 - 8, CT_Y + 60, C_ACCENT);
    gfx_text_center(&CP_FONT_LARGE, CT_Y + 90, "CryptPass", C_TEXT);
    gfx_text_center(&CP_FONT_BODY, CT_Y + 126, "Offline hardware password vault", C_DIM);
    char v[48];
    snprintf(v, sizeof(v), "Firmware %s", CP_FW_VERSION_STR);
    gfx_text_center(&CP_FONT_SMALL, CT_Y + 170, v, C_DIM);
    if (G.ses.recovered) gfx_text_center(&CP_FONT_SMALL, CT_Y + 196, "Note: newest vault copy damaged", C_WARN);
    ui_hints("Starting…");
}

static void boot_tick(uint32_t now)
{
    if (now - boot_at >= 700) boot_next();
}

static bool boot_key(const cp_key_t *k)
{
    (void)k;
    boot_next();
    return true;
}

screen_t SCR_BOOT = {.name = "boot", .enter = boot_enter, .render = boot_render, .tick = boot_tick, .key = boot_key};

/* =================================================================== SETUP */

enum { SU_WELCOME, SU_PW1, SU_PW2 };
static int su_step;
static tf_t su_pw1, su_pw2;
static bool su_restore;

static void setup_enter(void)
{
    su_step = SU_WELCOME;
    tf_init(&su_pw1, CP_MAX_MASTER_PW, true);
    tf_init(&su_pw2, CP_MAX_MASTER_PW, true);
}

static void setup_leave(void)
{
    tf_free(&su_pw1);
    tf_free(&su_pw2);
}

static void setup_render(void)
{
    ui_title("New vault");
    int x = MARGIN + 6, y = CT_Y + 14;
    if (su_step == SU_WELCOME) {
        gfx_text(&CP_FONT_LARGE, x, y, "Welcome to CryptPass", C_TEXT);
        const char *lines[] = {
            "No vault was found on this device.",
            "",
            "Create one protected by a master password.",
            "Choose a long passphrase (5+ random words).",
            "It cannot be recovered if forgotten:",
            "there is no backdoor. Export backups often.",
        };
        for (int i = 0; i < 6; i++) gfx_text(&CP_FONT_BODY, x, y + 44 + i * 24, lines[i], i >= 4 ? C_WARN : C_TEXT);
        ui_hints("OK Create new vault   R Restore backup over USB");
        return;
    }
    bool first = su_step == SU_PW1;
    gfx_text(&CP_FONT_BODY, x, y, first ? "Choose master password" : "Repeat master password", C_TEXT);
    tf_t *t = first ? &su_pw1 : &su_pw2;
    tf_draw(t, x, y + 32, CP_LCD_W - 2 * x, 36, true, &CP_FONT_BODY);
    if (first) {
        draw_strength(x, y + 80, CP_LCD_W - 2 * x, su_pw1.buf, su_pw1.len);
        char n[48];
        snprintf(n, sizeof(n), "%u characters (min %d)", (unsigned)utf8_count(su_pw1.buf, su_pw1.len), MIN_MASTER_LEN);
        gfx_text(&CP_FONT_SMALL, x, y + 110, n, C_DIM);
        gfx_text(&CP_FONT_SMALL, x, y + 140, "Tip: several unrelated words, e.g.", C_DIM);
        gfx_text(&CP_FONT_SMALL, x, y + 158, "\"orbit lemon crane velvet tundra\"", C_DIM);
    }
    ui_hints("OK Next  ESC Back  MENU Show/hide  SYM Symbols");
}

static int job_create(void *arg)
{
    (void)arg;
    return cp_session_create(&G.ses, su_pw1.buf, su_pw1.len, "CryptPass", (cp_kdf_type_t)G.set.kdf_type,
                             G.kdf_target_ms);
}

static void setup_result(int id, int v)
{
    if (id == 1 && v == 1) su_step = SU_PW2; /* accepted weak-ish password */
    if (id == 2 && v > 0) tf_insert(su_step == SU_PW1 ? &su_pw1 : &su_pw2, (uint32_t)v);
}

static bool setup_key(const cp_key_t *k)
{
    if (su_step == SU_WELCOME) {
        if (k->code == K_OK || k->code == K_ENTER) su_step = SU_PW1;
        if (k->code == K_CHAR && (k->ch == 'r' || k->ch == 'R')) {
            su_restore = true;
            usb_open();
        }
        return true;
    }
    tf_t *t = su_step == SU_PW1 ? &su_pw1 : &su_pw2;
    if (k->code == K_ESC) {
        tf_clear(t);
        su_step = su_step == SU_PW2 ? SU_PW1 : SU_WELCOME;
        return true;
    }
    if (k->code == K_MENU) {
        t->reveal = !t->reveal;
        return true;
    }
    if (k->code == K_SYM) {
        dlg_symbols(2);
        return true;
    }
    if (k->code == K_OK || k->code == K_ENTER) {
        if (su_step == SU_PW1) {
            int bits = cp_strength_bits(su_pw1.buf, su_pw1.len);
            if (utf8_count(su_pw1.buf, su_pw1.len) < MIN_MASTER_LEN) {
                ui_toast("Too short: use at least 10 characters", C_BAD);
            } else if (bits < MIN_MASTER_BITS) {
                ui_toast("Too weak: add more random words", C_BAD);
            } else if (bits < WARN_MASTER_BITS) {
                dlg_confirm(1, "Weak master password",
                            "Estimated strength is below 50 bits. A stolen device could be attacked offline "
                            "by a lab. Use it anyway?",
                            true);
            } else {
                su_step = SU_PW2;
            }
        } else {
            if (su_pw1.len != su_pw2.len || !cp_ct_equal(su_pw1.buf, su_pw2.buf, su_pw1.len)) {
                tf_clear(&su_pw2);
                ui_toast("Passwords do not match", C_BAD);
            } else {
                ui_job(job_create, NULL, JOB_CREATE, "Creating vault…");
            }
        }
        return true;
    }
    return tf_key(t, k);
}

static void setup_job_done(uint32_t id, int rc)
{
    if (id != JOB_CREATE) return;
    tf_clear(&su_pw1);
    tf_clear(&su_pw2);
    if (rc) {
        su_step = SU_PW1;
        ui_error(rc);
        return;
    }
    ui_reset_to(&SCR_MAIN);
    ui_toast("Vault created. Export a backup soon.", C_OK);
}

screen_t SCR_SETUP = {.name = "setup",
                      .enter = setup_enter,
                      .leave = setup_leave,
                      .render = setup_render,
                      .key = setup_key,
                      .job_done = setup_job_done,
                      .result = setup_result,
                      .secret = true};

void setup_open_restore(void)
{
    su_restore = true;
}

/* ==================================================================== LOCK */

static tf_t lk_tf;
static bool lk_pin_mode;
static char lk_msg[64];
static uint16_t lk_msg_color;

static void lock_enter(void)
{
    tf_init(&lk_tf, CP_MAX_MASTER_PW, true);
    lk_pin_mode = cp_qu_armed();
    lk_msg[0] = 0;
}

static void lock_leave(void)
{
    tf_free(&lk_tf);
}

static void lock_render(void)
{
    ui_title("Locked");
    int x = 40, w = CP_LCD_W - 80;
    gfx_icon(ICON_LOCK, CP_LCD_W / 2 - 8, CT_Y + 18, C_ACCENT);
    gfx_text_center(&CP_FONT_LARGE, CT_Y + 42, "CryptPass is locked", C_TEXT);
    const char *label = lk_pin_mode ? "Quick-unlock PIN" : "Master password";
    gfx_text(&CP_FONT_BODY, x, CT_Y + 92, label, C_DIM);
    tf_draw(&lk_tf, x, CT_Y + 118, w, 38, true, &CP_FONT_BODY);
    uint32_t wait = cp_lockpolicy_wait_s();
    char info[80];
    if (wait && !lk_pin_mode) {
        snprintf(info, sizeof(info), "Too many attempts. Try again in %lu:%02lu", (unsigned long)(wait / 60),
                 (unsigned long)(wait % 60));
        gfx_text(&CP_FONT_BODY, x, CT_Y + 170, info, C_BAD);
    } else if (lk_msg[0]) {
        gfx_text(&CP_FONT_BODY, x, CT_Y + 170, lk_msg, lk_msg_color);
    }
    if (lk_pin_mode) {
        snprintf(info, sizeof(info), "%u PIN attempts left", cp_qu_attempts_left());
        gfx_text(&CP_FONT_SMALL, x, CT_Y + 200, info, C_DIM);
    } else if (cp_lockpolicy_failures()) {
        snprintf(info, sizeof(info), "%lu failed attempt(s) since last unlock", (unsigned long)cp_lockpolicy_failures());
        gfx_text(&CP_FONT_SMALL, x, CT_Y + 200, info, C_WARN);
    }
    if (G.ses.recovered) gfx_text(&CP_FONT_SMALL, x, CP_LCD_H - HB_H - 20, "Newest vault copy damaged: previous version will open", C_WARN);
    ui_hints(cp_qu_armed() ? "OK Unlock  MENU PIN/password  SYM Symbols  Hold PWR: power"
                           : "OK Unlock  MENU Show/hide  SYM Symbols  Hold PWR: power");
}

static int job_unlock(void *arg)
{
    (void)arg;
    return cp_session_unlock(&G.ses, lk_tf.buf, lk_tf.len);
}

static int job_unlock_pin(void *arg)
{
    (void)arg;
    return cp_session_unlock_pin(&G.ses, lk_tf.buf, lk_tf.len);
}

static void lock_result(int id, int v)
{
    if (id == 1 && v > 0) tf_insert(&lk_tf, (uint32_t)v);
}

static bool lock_key(const cp_key_t *k)
{
    if (k->code == K_MENU) {
        if (cp_qu_armed()) {
            lk_pin_mode = !lk_pin_mode;
            tf_clear(&lk_tf);
            lk_msg[0] = 0;
        } else {
            lk_tf.reveal = !lk_tf.reveal;
        }
        return true;
    }
    if (k->code == K_SYM) {
        dlg_symbols(1);
        return true;
    }
    if (k->code == K_OK || k->code == K_ENTER) {
        if (lk_tf.len == 0) return true;
        if (!lk_pin_mode && cp_lockpolicy_wait_s()) {
            ui_toast("Please wait before the next attempt", C_WARN);
            return true;
        }
        if (lk_pin_mode) ui_job(job_unlock_pin, NULL, JOB_UNLOCK_PIN, "Unlocking…");
        else ui_job(job_unlock, NULL, JOB_UNLOCK, "Unlocking…");
        return true;
    }
    if (k->code == K_ESC) {
        tf_clear(&lk_tf);
        return true;
    }
    return tf_key(&lk_tf, k);
}

static void lock_job_done(uint32_t id, int rc)
{
    if (id != JOB_UNLOCK && id != JOB_UNLOCK_PIN) return;
    tf_clear(&lk_tf);
    if (rc == CP_OK) {
        bool rec = G.ses.recovered;
        ui_reset_to(&SCR_MAIN);
        int64_t now = cp_plat_unix_time();
        if (rec) ui_toast("Opened previous version (newest copy damaged)", C_WARN);
        else if (!G.set.last_backup || (now > 0 && now - (int64_t)G.set.last_backup > 30LL * 86400))
            ui_toast("No backup in 30+ days: export one (USB mode)", C_WARN);
        return;
    }
    if (rc == CP_ERR_AUTH) {
        snprintf(lk_msg, sizeof(lk_msg), lk_pin_mode ? "Wrong PIN" : "Wrong password");
        lk_msg_color = C_BAD;
        if (lk_pin_mode && !cp_qu_armed()) {
            lk_pin_mode = false;
            snprintf(lk_msg, sizeof(lk_msg), "PIN disabled - use master password");
        }
    } else if (rc == CP_ERR_LOCKED_OUT) {
        lk_msg[0] = 0;
    } else {
        snprintf(lk_msg, sizeof(lk_msg), "%s", cp_err_str(rc));
        lk_msg_color = C_BAD;
    }
}

static void lock_tick(uint32_t now)
{
    (void)now;
    if (cp_lockpolicy_wait_s()) ui_redraw(); /* countdown */
}

screen_t SCR_LOCK = {.name = "lock",
                     .enter = lock_enter,
                     .leave = lock_leave,
                     .render = lock_render,
                     .key = lock_key,
                     .job_done = lock_job_done,
                     .tick = lock_tick,
                     .result = lock_result,
                     .secret = true};

/* =================================================================== POWER */

static const char *const PWR_ITEMS[] = {"Lock now", "Power off", "Cancel"};

static void power_enter(void)
{
    dlg_choose(1, "Power", PWR_ITEMS, 3, 0);
}

static void power_result(int id, int v)
{
    (void)id;
    ui_pop(); /* remove the power screen itself */
    if (v == 0) {
        if (G.ses.state == CP_SES_UNLOCKED) ui_lock("Locked");
    } else if (v == 1) {
        ui_lock(NULL);
        cp_plat_backlight(0);
        cp_plat_display_power(false);
        G.display_off = true;
        cp_plat_ship_mode();
    }
}

static void power_render(void)
{
    ui_title("Power");
}

screen_t SCR_POWER = {.name = "power", .enter = power_enter, .render = power_render, .result = power_result};
