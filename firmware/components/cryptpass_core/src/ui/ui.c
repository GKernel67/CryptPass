/*
 * UI core: screen stack, event dispatch, locking, timers, jobs, chrome.
 * SPDX-License-Identifier: Apache-2.0
 */
#include <stdio.h>
#include <string.h>

#include "cp/lockpolicy.h"
#include "cp/quickunlock.h"
#include "cp/rng.h"
#include "cp/secmem.h"
#include "ui_int.h"

app_t G;

const uint32_t AUTOLOCK_S[5] = {30, 60, 300, 600, 0};
const char *const AUTOLOCK_LABEL[5] = {"30 seconds", "1 minute", "5 minutes", "10 minutes", "Never"};
const uint32_t REVEAL_S[3] = {15, 30, 60};

#define DIM_AFTER_MS 30000u
#define SLEEP_LOCKED_AFTER_MS 30000u
#define CLIP_MS 30000u
#define TOAST_MS 2500u

void gfx_force_full(void);

/* ------------------------------------------------------------- settings */

static void settings_defaults(settings_t *s)
{
    memset(s, 0, sizeof(*s));
    s->version = 1;
    s->autolock_idx = 2; /* 5 minutes (PRD F-LOCK-01) */
    s->brightness = 50;
    s->keyclick = 1;
    s->reveal_idx = 0;
    s->cipher = CP_CIPHER_AES256_CBC;
    s->kdf_type = CP_KDF_ARGON2D;
}

static void settings_load(void)
{
    settings_t s;
    size_t len = sizeof(s);
    if (cp_kv_get_blob("settings", &s, &len) != CP_OK || len != sizeof(s) || s.version != 1 ||
        s.autolock_idx > 4 || s.reveal_idx > 2 || s.brightness < 10 || s.brightness > 100)
        settings_defaults(&s);
    G.set = s;
}

void settings_save(void)
{
    (void)cp_kv_set_blob("settings", &G.set, sizeof(G.set));
}

/* ----------------------------------------------------------------- stack */

screen_t *ui_top(void)
{
    return G.depth ? G.stack[G.depth - 1] : NULL;
}

void ui_redraw(void)
{
    G.redraw = true;
}

void ui_push(screen_t *s)
{
    if (G.depth >= (int)CP_ARRAY_LEN(G.stack)) return;
    G.stack[G.depth++] = s;
    G.title = NULL;
    G.hints = NULL;
    if (s->enter) s->enter();
    ui_redraw();
}

void ui_pop(void)
{
    if (G.depth == 0) return;
    screen_t *s = G.stack[--G.depth];
    if (s->leave) s->leave();
    G.title = NULL;
    G.hints = NULL;
    screen_t *t = ui_top();
    if (t && t->resume) t->resume();
    ui_redraw();
}

void ui_replace(screen_t *s)
{
    if (G.depth) {
        screen_t *o = G.stack[--G.depth];
        if (o->leave) o->leave();
    }
    ui_push(s);
}

void ui_reset_to(screen_t *s)
{
    while (G.depth) {
        screen_t *o = G.stack[--G.depth];
        if (o->leave) o->leave();
    }
    ui_push(s);
}

/* ---------------------------------------------------------------- chrome */

void ui_title(const char *t)
{
    G.title = t;
}

void ui_hints(const char *h)
{
    G.hints = h;
}

void ui_toast(const char *msg, uint16_t color)
{
    snprintf(G.toast, sizeof(G.toast), "%s", msg);
    G.toast_color = color;
    G.toast_until = G.now + TOAST_MS;
    ui_redraw();
}

void ui_error(int rc)
{
    ui_toast(cp_err_str(rc), C_BAD);
}

static void draw_status_bar(void)
{
    gfx_fill(0, 0, CP_LCD_W, SB_H, C_PANEL);
    gfx_hline(0, SB_H - 1, CP_LCD_W, C_LINE);
    bool unlocked = G.ses.state == CP_SES_UNLOCKED;
    gfx_icon(unlocked ? ICON_UNLOCK : ICON_LOCK, 6, 4, unlocked ? C_OK : C_DIM);
    gfx_text_clip(&CP_FONT_SMALL, 28, 4, G.title ? G.title : "CryptPass", C_TEXT, 300);
    int x = CP_LCD_W - 8;
    if (G.pwr.valid) {
        char pct[8];
        snprintf(pct, sizeof(pct), "%u%%", G.pwr.soc_pct);
        x -= gfx_text_width(&CP_FONT_SMALL, pct);
        gfx_text(&CP_FONT_SMALL, x, 4, pct, C_TEXT);
        x -= (G.pwr.usb_present ? 46 : 30);
        gfx_battery(x, 3, G.pwr.soc_pct, G.pwr.usb_present && G.pwr.chg != CP_CHG_DONE);
    }
    if (G.usb_mode) {
        x -= 20;
        gfx_icon(ICON_USB, x, 4, C_ACCENT);
    }
    if (G.clip_len) {
        x -= 20;
        gfx_icon(ICON_LIST, x, 4, C_WARN);
    }
    if (G.act.warn_hot) {
        x -= 20;
        gfx_icon(ICON_WARN, x, 4, C_BAD);
    }
}

static void draw_hint_bar(void)
{
    int y = CP_LCD_H - HB_H;
    gfx_fill(0, y, CP_LCD_W, HB_H, C_PANEL);
    gfx_hline(0, y, CP_LCD_W, C_LINE);
    if (G.hints) gfx_text_clip(&CP_FONT_SMALL, 8, y + 3, G.hints, C_DIM, CP_LCD_W - 8);
}

static void draw_toast(void)
{
    if (!G.toast[0] || (int32_t)(G.toast_until - G.now) <= 0) return;
    int w = gfx_text_width(&CP_FONT_BODY, G.toast) + 24;
    if (w > CP_LCD_W - 20) w = CP_LCD_W - 20;
    int x = (CP_LCD_W - w) / 2, y = CP_LCD_H - HB_H - 44;
    gfx_fill(x, y, w, 34, C_PANEL);
    gfx_rect(x, y, w, 34, G.toast_color);
    gfx_text_clip(&CP_FONT_BODY, x + 12, y + 7, G.toast, C_TEXT, x + w - 8);
}

static void draw_busy(void)
{
    gfx_fill(0, CT_Y, CP_LCD_W, CT_H, C_BG);
    gfx_text_center(&CP_FONT_LARGE, CT_Y + 90, G.busy_msg, C_TEXT);
    /* spinner: 8 dots, one highlighted, driven by time */
    int phase = (int)((G.now / 125) % 8);
    static const int8_t dx[8] = {0, 14, 20, 14, 0, -14, -20, -14}, dy[8] = {-20, -14, 0, 14, 20, 14, 0, -14};
    for (int i = 0; i < 8; i++)
        gfx_fill(CP_LCD_W / 2 + dx[i] - 3, CT_Y + 170 + dy[i] - 3, 6, 6, i == phase ? C_ACCENT : C_LINE);
    char t[32];
    snprintf(t, sizeof(t), "%lu.%lu s", (unsigned long)((G.now - G.busy_start) / 1000),
             (unsigned long)(((G.now - G.busy_start) / 100) % 10));
    gfx_text_center(&CP_FONT_SMALL, CT_Y + 210, t, C_DIM);
}

static void render(void)
{
    if (G.display_off) return;
    gfx_begin();
    screen_t *t = ui_top();
    gfx_clear(C_BG);
    if (G.busy) {
        draw_busy();
        G.hints = "Please wait";
    } else if (t && t->render) {
        t->render();
    }
    draw_status_bar();
    draw_hint_bar();
    draw_toast();
    gfx_end();
    G.redraw = false;
}

/* ------------------------------------------------------------- clipboard */

void clip_set(const char *label, const char *s, size_t n)
{
    if (!G.clip) G.clip = (char *)cp_secure_alloc(512);
    if (!G.clip) return;
    if (n > 511) n = 511;
    cp_memzero(G.clip, 512);
    memcpy(G.clip, s, n);
    G.clip_len = n;
    G.clip_until = G.now + CLIP_MS;
    char msg[64];
    snprintf(msg, sizeof(msg), "%s copied (clears in 30 s)", label);
    ui_toast(msg, C_ACCENT);
}

void clip_clear(void)
{
    if (G.clip) cp_memzero(G.clip, 512);
    G.clip_len = 0;
}

/* ----------------------------------------------------------------- locking */

void ui_lock(const char *reason)
{
    if (G.busy) {
        G.pending_lock = true;
        return;
    }
    clip_clear();
    dlg_prompt_wipe();
    if (G.usb_mode) {
        cp_plat_usb_mode(false);
        G.usb_mode = false;
    }
    /* Pop every screen first so their leave() wipes edit buffers. */
    while (G.depth) {
        screen_t *o = G.stack[--G.depth];
        if (o->leave) o->leave();
    }
    if (G.ses.state == CP_SES_UNLOCKED) cp_session_lock(&G.ses);
    cp_plat_status_led(false);
    /* Clear the frame buffer (it may contain secrets as pixels). */
    uint16_t *fb = cp_plat_framebuffer();
    cp_memzero(fb, (size_t)CP_LCD_W * CP_LCD_H * 2);
    gfx_force_full();
    ui_push(G.ses.state == CP_SES_NO_VAULT ? &SCR_SETUP : &SCR_LOCK);
    if (reason) ui_toast(reason, C_WARN);
    G.last_activity = G.now;
}

/* -------------------------------------------------------------------- jobs */

void ui_job(cp_job_fn fn, void *arg, uint32_t id, const char *msg)
{
    G.busy = true;
    G.busy_job = id;
    G.busy_start = G.now;
    snprintf(G.busy_msg, sizeof(G.busy_msg), "%s", msg);
    render(); /* show busy screen before a synchronous (simulator) job runs */
    if (cp_plat_submit_job(fn, arg, id) != CP_OK) {
        G.busy = false;
        ui_toast("Could not start task", C_BAD);
    }
}

static int job_save(void *arg)
{
    (void)arg;
    return cp_session_save(&G.ses);
}

void ui_save(void)
{
    ui_job(job_save, NULL, JOB_SAVE, "Saving…");
}

/* ------------------------------------------------------------------- power */

static void apply_backlight(void)
{
    uint8_t b = G.set.brightness;
    if (G.dimmed) b = CP_MIN(b, (uint8_t)20);
    if (b > G.act.backlight_cap) b = G.act.backlight_cap;
    cp_plat_backlight(G.display_off ? 0 : b);
}

static void display_on(void)
{
    if (!G.display_off && !G.dimmed) return;
    if (G.display_off) {
        cp_plat_display_power(true);
        gfx_force_full();
    }
    G.display_off = false;
    G.dimmed = false;
    apply_backlight();
    ui_redraw();
}

static void handle_power(void)
{
    cp_plat_power_info(&G.pwr);
    cp_policy_eval(&G.pwr, &G.pol, &G.act);
    cp_plat_charge_enable(G.act.charge_enable);
    if (G.act.warn_low) ui_toast("Battery low (15%)", C_WARN);
    if (G.act.warn_critical) ui_toast("Battery critical - charge now", C_BAD);
    if (G.act.lock_now && G.ses.state == CP_SES_UNLOCKED) ui_lock("Locked (power/thermal)");
    if (G.act.shutdown_now && !G.busy) {
        ui_lock(NULL);
        cp_plat_display_power(false);
        cp_plat_ship_mode();
    }
    apply_backlight();
    ui_redraw();
}

/* -------------------------------------------------------------------- init */

void cp_ui_set_kdf_target(uint32_t ms)
{
    G.kdf_target_ms = ms;
}

void cp_ui_deinit(void)
{
    while (G.depth) {
        screen_t *o = G.stack[--G.depth];
        if (o->leave) o->leave();
    }
    cp_session_lock(&G.ses);
    if (G.clip) cp_secure_free(G.clip);
    G.clip = NULL;
    dlg_prompt_wipe();
    memset(&G, 0, sizeof(G));
}

void cp_ui_init(void)
{
    if (G.depth || G.clip || G.ses.T) cp_ui_deinit();
    memset(&G, 0, sizeof(G));
    G.kdf_target_ms = 1500;
    G.now = cp_plat_millis();
    G.last_activity = G.now;
    settings_load();
    cp_lockpolicy_init(NULL);
    cp_rng_init();
    int rc = cp_session_init(&G.ses, cp_plat_vault_bdev());
    cp_plat_display_power(true);
    cp_plat_status_led(false);
    cp_plat_usb_mode(false);
    handle_power();
    gfx_force_full();
    ui_push(&SCR_BOOT);
    if (rc) ui_error(rc);
    render();
}

/* ----------------------------------------------------------------- dispatch */

static void on_key(const cp_key_t *k)
{
    G.last_activity = G.now;
    if (G.display_off || G.dimmed) {
        bool was_off = G.display_off;
        display_on();
        if (was_off) return; /* first key only wakes the display */
    }
    uint8_t buf[4];
    memcpy(buf, &G.now, 4);
    cp_rng_mix(buf, sizeof(buf)); /* keypress timing jitter as extra (non-critical) entropy */
    if (G.set.keyclick) cp_plat_beep(4000, 4);

    if (G.busy) {
        if (k->code == K_LOCK || k->code == K_POWER) G.pending_lock = true;
        return;
    }
    if (k->code == K_LOCK) {
        if (G.ses.state == CP_SES_UNLOCKED) ui_lock("Locked");
        return;
    }
    if (k->code == K_POWER) {
        if (G.ses.state == CP_SES_UNLOCKED) {
            ui_lock("Locked");
        } else {
            G.display_off = true;
            cp_plat_backlight(0);
            cp_plat_display_power(false);
        }
        return;
    }
    if (k->code == K_POWER_HOLD) {
        ui_push(&SCR_POWER);
        return;
    }
    screen_t *t = ui_top();
    if (t && t->key) t->key(k);
    ui_redraw();
}

static void on_tick(void)
{
    uint32_t idle = G.now - G.last_activity;
    /* toast expiry */
    if (G.toast[0] && (int32_t)(G.toast_until - G.now) <= 0) {
        G.toast[0] = 0;
        ui_redraw();
    }
    /* clipboard expiry */
    if (G.clip_len && (int32_t)(G.clip_until - G.now) <= 0) {
        clip_clear();
        ui_toast("Clipboard cleared", C_DIM);
    }
    if (G.busy) {
        ui_redraw(); /* spinner */
        return;
    }
    if (G.ses.state == CP_SES_UNLOCKED) {
        uint32_t al = AUTOLOCK_S[G.set.autolock_idx];
        if (al && idle >= al * 1000u) {
            ui_lock("Auto-locked");
            return;
        }
        if (!G.dimmed && idle >= DIM_AFTER_MS) {
            G.dimmed = true;
            apply_backlight();
        }
    } else if (!G.display_off && !G.usb_mode && idle >= SLEEP_LOCKED_AFTER_MS) {
        /* Locked and idle: display off, then deep sleep (vault already wiped). */
        G.display_off = true;
        cp_plat_backlight(0);
        cp_plat_display_power(false);
        cp_plat_deep_sleep();
    }
    screen_t *t = ui_top();
    if (t && t->tick) t->tick(G.now);
}

void cp_ui_handle_event(const cp_event_t *ev)
{
    G.now = cp_plat_millis();
    switch (ev->type) {
    case CP_EV_KEY: on_key(&ev->key); break;
    case CP_EV_TICK: on_tick(); break;
    case CP_EV_POWER: handle_power(); break;
    case CP_EV_JOB_DONE: {
        if (!G.busy || ev->job_id != G.busy_job) break;
        G.busy = false;
        cp_burn_stack(2048);
        G.last_activity = G.now;
        screen_t *t = ui_top();
        if (t && t->job_done) t->job_done(ev->job_id, ev->rc);
        if (G.pending_lock) {
            G.pending_lock = false;
            if (G.ses.state == CP_SES_UNLOCKED) ui_lock("Locked");
        }
        ui_redraw();
        break;
    }
    case CP_EV_USB_FRAME: {
        if (!G.usb_mode || !ev->frame) break;
        /* Frames are handled by the USB screen, which may be under a dialog. */
        SCR_USB.usb(ev->frame);
        break;
    }
    default: break;
    }
    cp_plat_status_led(G.ses.state == CP_SES_UNLOCKED);
    if (G.redraw) render();
}

/* ---------------------------------------------------------- introspection */

const char *cp_ui_screen_name(void)
{
    screen_t *t = ui_top();
    return t ? t->name : "";
}

bool cp_ui_unlocked(void)
{
    return G.ses.state == CP_SES_UNLOCKED;
}

bool cp_ui_busy(void)
{
    return G.busy;
}

bool cp_ui_usb_mode(void)
{
    return G.usb_mode;
}

cp_session_t *cp_ui_session(void)
{
    return &G.ses;
}

const char *cp_ui_toast(void)
{
    return ((int32_t)(G.toast_until - G.now) > 0) ? G.toast : "";
}
