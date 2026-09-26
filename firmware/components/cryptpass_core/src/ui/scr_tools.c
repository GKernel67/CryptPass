/*
 * Password generator, settings, database management, device info, battery.
 * SPDX-License-Identifier: Apache-2.0
 */
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "cp/lockpolicy.h"
#include "cp/pwgen.h"
#include "cp/quickunlock.h"
#include "cp/secmem.h"
#include "ui_int.h"

/* ============================================================== GENERATOR */

static cp_pwgen_opts_t g_opt;
static bool g_opt_init;
static char *g_pw; /* secure 65 */
static bool g_pick, g_picked;
static lst_t g_lst;
enum { G_LEN, G_UP, G_LO, G_DIG, G_SYM, G_AMB, G_USE, G_ROWS };

static void gen_regen(void)
{
    if (!g_pw) g_pw = (char *)cp_secure_alloc(CP_PWGEN_MAX + 1);
    if (!g_pw) return;
    if (cp_pwgen_generate(&g_opt, g_pw, CP_PWGEN_MAX + 1) != CP_OK) {
        cp_memzero(g_pw, CP_PWGEN_MAX + 1);
        ui_toast("Select at least one character class", C_WARN);
    }
}

void gen_open(bool pick)
{
    if (!g_opt_init) {
        cp_pwgen_defaults(&g_opt);
        g_opt_init = true;
    }
    g_pick = pick;
    g_picked = false;
    memset(&g_lst, 0, sizeof(g_lst));
    ui_push(&SCR_GEN);
}

bool gen_take(char *out, size_t cap)
{
    if (!g_picked || !g_pw) return false;
    size_t n = strlen(g_pw);
    if (n + 1 > cap) return false;
    memcpy(out, g_pw, n + 1);
    cp_memzero(g_pw, CP_PWGEN_MAX + 1);
    g_picked = false;
    return true;
}

void gen_discard(void)
{
    if (g_pw) cp_memzero(g_pw, CP_PWGEN_MAX + 1);
    g_picked = false;
}

static void gen_enter(void)
{
    gen_regen();
}

static void gen_leave(void)
{
    if (g_pw && !g_picked) cp_memzero(g_pw, CP_PWGEN_MAX + 1);
}

static void gen_row(int i, int x, int y, int w, int h, bool sel)
{
    static const char *const L[] = {"Length", "Uppercase A-Z", "Lowercase a-z", "Digits 0-9", "Symbols !@#…",
                                    "Exclude look-alikes (0O1lI|)", "Use this password"};
    uint16_t c = sel ? C_WHITE : C_TEXT;
    gfx_text(&CP_FONT_BODY, x + 12, y + (h - 20) / 2, L[i], i == G_USE ? C_OK : c);
    char v[16] = "";
    bool flags[] = {false, g_opt.upper, g_opt.lower, g_opt.digits, g_opt.symbols, g_opt.exclude_ambiguous};
    if (i == G_LEN) snprintf(v, sizeof(v), "< %u >", g_opt.length);
    else if (i < G_USE) snprintf(v, sizeof(v), "%s", flags[i] ? "[x]" : "[ ]");
    gfx_text(&CP_FONT_BODY, x + w - 20 - gfx_text_width(&CP_FONT_BODY, v), y + (h - 20) / 2, v, c);
}

static void gen_render(void)
{
    ui_title("Password generator");
    g_lst.count = g_pick ? G_ROWS : G_ROWS - 1;
    lst_draw(&g_lst, 0, CT_Y + 2, CP_LCD_W, g_lst.count * 28, 28, gen_row);
    int py = CT_Y + 2 + g_lst.count * 28 + 4;
    gfx_fill(0, py, CP_LCD_W, CT_Y + CT_H - py, C_PANEL);
    if (g_pw && g_pw[0]) {
        draw_password_grouped(g_pw, strlen(g_pw), MARGIN, py + 6, CP_LCD_W - 2 * MARGIN, &CP_FONT_BODY);
        char e[64];
        snprintf(e, sizeof(e), "Entropy: %d bits (pool %d chars, CSPRNG)", cp_pwgen_entropy_bits(&g_opt),
                 cp_pwgen_pool_size(&g_opt));
        gfx_text(&CP_FONT_SMALL, MARGIN, CT_Y + CT_H - 20, e, C_OK);
    }
    ui_hints(g_pick ? "G New  C Copy  LEFT/RIGHT Length  OK Toggle/Use  ESC Back"
                    : "G New  C Copy  LEFT/RIGHT Length  OK Toggle  ESC Back");
}

static bool gen_key(const cp_key_t *k)
{
    if (k->code == K_UP || k->code == K_DOWN) return lst_key(&g_lst, k);
    int r = g_lst.sel;
    if ((k->code == K_LEFT || k->code == K_RIGHT || k->code == K_PGUP || k->code == K_PGDN) && r == G_LEN) {
        int d = k->code == K_LEFT ? -1 : k->code == K_RIGHT ? 1 : k->code == K_PGUP ? 8 : -8;
        int L = g_opt.length + d;
        g_opt.length = (uint8_t)CP_MIN(CP_MAX(L, CP_PWGEN_MIN), CP_PWGEN_MAX);
        gen_regen();
        return true;
    }
    if (k->code == K_OK || k->code == K_ENTER) {
        switch (r) {
        case G_UP: g_opt.upper = !g_opt.upper; break;
        case G_LO: g_opt.lower = !g_opt.lower; break;
        case G_DIG: g_opt.digits = !g_opt.digits; break;
        case G_SYM: g_opt.symbols = !g_opt.symbols; break;
        case G_AMB: g_opt.exclude_ambiguous = !g_opt.exclude_ambiguous; break;
        case G_USE:
            if (g_pw && g_pw[0]) {
                g_picked = true;
                ui_pop();
            }
            return true;
        default: break;
        }
        gen_regen();
        return true;
    }
    if (k->code == K_ESC) {
        ui_pop();
        return true;
    }
    if (k->code == K_CHAR && (k->ch == 'g' || k->ch == 'G')) {
        gen_regen();
        return true;
    }
    if (k->code == K_CHAR && (k->ch == 'c' || k->ch == 'C') && g_pw && g_pw[0]) {
        clip_set("Password", g_pw, strlen(g_pw));
        return true;
    }
    return false;
}

screen_t SCR_GEN = {.name = "generator",
                    .enter = gen_enter,
                    .leave = gen_leave,
                    .render = gen_render,
                    .key = gen_key,
                    .secret = true};

/* =============================================================== SETTINGS */

enum { S_AUTOLOCK, S_BRIGHT, S_CLICK, S_REVEAL, S_PIN, S_PHRASE, S_TIME, S_CIPHER, S_WIFI, S_BT, S_ROWS };
static lst_t s_lst = {.count = S_ROWS};
static tf_t s_pin1;

static void fmt_now(char *out, size_t cap)
{
    int64_t t = cp_plat_unix_time();
    if (t < 1600000000) {
        snprintf(out, cap, "not set");
        return;
    }
    time_t tt = (time_t)t;
    struct tm tm;
    gmtime_r(&tt, &tm);
    strftime(out, cap, "%Y-%m-%d %H:%M UTC", &tm);
}

static void settings_row(int i, int x, int y, int w, int h, bool sel)
{
    static const char *const L[] = {"Auto-lock", "Brightness", "Key click", "Reveal timeout", "Quick-unlock PIN",
                                    "Anti-phishing phrase", "Date & time", "Cipher for saving", "Wi-Fi",
                                    "Bluetooth"};
    char v[64] = "";
    uint16_t vc = sel ? C_WHITE : C_TEXT;
    switch (i) {
    case S_AUTOLOCK: snprintf(v, sizeof(v), "< %s >", AUTOLOCK_LABEL[G.set.autolock_idx]); break;
    case S_BRIGHT: snprintf(v, sizeof(v), "< %u%% >", G.set.brightness); break;
    case S_CLICK: snprintf(v, sizeof(v), "%s", G.set.keyclick ? "On" : "Off"); break;
    case S_REVEAL: snprintf(v, sizeof(v), "< %lu s >", (unsigned long)REVEAL_S[G.set.reveal_idx]); break;
    case S_PIN:
        snprintf(v, sizeof(v), "%s", !cp_qu_available() ? "Unavailable (no device key)" : cp_qu_armed() ? "On" : "Off");
        if (!cp_qu_available()) vc = C_DIM;
        break;
    case S_PHRASE: snprintf(v, sizeof(v), "%s", G.ses.db.phrase && *G.ses.db.phrase ? "Set" : "Not set"); break;
    case S_TIME: fmt_now(v, sizeof(v)); break;
    case S_CIPHER: snprintf(v, sizeof(v), "%s", G.set.cipher == CP_CIPHER_CHACHA20 ? "ChaCha20" : "AES-256"); break;
    case S_WIFI:
    case S_BT:
        snprintf(v, sizeof(v), "OFF (not in this build)");
        vc = C_DIM;
        break;
    default: break;
    }
    gfx_text(&CP_FONT_BODY, x + 12, y + (h - 20) / 2, L[i], sel ? C_WHITE : C_TEXT);
    gfx_text_clip(&CP_FONT_SMALL, x + w - 16 - gfx_text_width(&CP_FONT_SMALL, v), y + (h - 16) / 2, v, vc, x + w - 8);
}

static void settings_render(void)
{
    ui_title("Settings");
    lst_draw(&s_lst, 0, CT_Y + 2, CP_LCD_W, CT_H - 4, 27, settings_row);
    ui_hints("LEFT/RIGHT Change  OK Select  ESC Back");
}

static void settings_leave(void)
{
    tf_free(&s_pin1);
    settings_save();
}

static void apply_cipher(void)
{
    G.ses.wopts.cipher = (cp_cipher_id_t)G.set.cipher;
}

static void settings_result(int id, int v)
{
    size_t n;
    const char *t;
    switch (id) {
    case 1: /* PIN first entry */
        if (v != 1) break;
        t = dlg_prompt_text(&n);
        if (n < CP_QU_PIN_MIN || n > CP_QU_PIN_MAX) {
            ui_toast("PIN must be 4-12 characters", C_BAD);
            break;
        }
        tf_free(&s_pin1);
        tf_init(&s_pin1, CP_QU_PIN_MAX, true);
        tf_set(&s_pin1, t, n);
        dlg_prompt(2, "Repeat PIN", "Enter the same PIN again", true, CP_QU_PIN_MAX, NULL);
        break;
    case 2:
        if (v != 1) break;
        t = dlg_prompt_text(&n);
        if (n != s_pin1.len || !cp_ct_equal(t, s_pin1.buf, n)) {
            ui_toast("PINs do not match", C_BAD);
        } else {
            int rc = cp_session_set_pin(&G.ses, s_pin1.buf, s_pin1.len);
            if (rc) ui_error(rc);
            else ui_toast("Quick-unlock PIN enabled until power-off", C_OK);
        }
        tf_free(&s_pin1);
        dlg_prompt_wipe();
        break;
    case 3: /* disable PIN */
        if (v == 1) {
            cp_qu_disarm();
            ui_toast("Quick-unlock PIN disabled", C_OK);
        }
        break;
    case 4: /* phrase */
        if (v != 1) break;
        t = dlg_prompt_text(&n);
        cp_db_set_str(&G.ses.db, &G.ses.db.phrase, t, n);
        G.ses.db.dirty = true;
        ui_save();
        break;
    case 5: { /* time */
        if (v != 1) break;
        t = dlg_prompt_text(&n);
        int Y, M, D, h, m;
        if (sscanf(t, "%d-%d-%d %d:%d", &Y, &M, &D, &h, &m) == 5 && Y >= 2024 && Y < 2100 && M >= 1 && M <= 12 &&
            D >= 1 && D <= 31 && h >= 0 && h < 24 && m >= 0 && m < 60) {
            /* timegm() is not portable: days-from-civil (H. Hinnant) */
            int64_t y = Y - (M <= 2);
            int64_t era = (y >= 0 ? y : y - 399) / 400;
            int64_t yoe = y - era * 400;
            int64_t doy = (153 * (M + (M > 2 ? -3 : 9)) + 2) / 5 + D - 1;
            int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
            int64_t days = era * 146097 + doe - 719468;
            cp_plat_set_unix_time(days * 86400 + h * 3600 + m * 60);
            ui_toast("Time set (UTC)", C_OK);
        } else {
            ui_toast("Format: YYYY-MM-DD HH:MM", C_BAD);
        }
        break;
    }
    default: break;
    }
}

static void settings_job_done(uint32_t id, int rc)
{
    if (id == JOB_SAVE) {
        if (rc) ui_error(rc);
        else ui_toast("Saved", C_OK);
    }
}

static bool settings_key(const cp_key_t *k)
{
    if (k->code == K_UP || k->code == K_DOWN || k->code == K_HOME || k->code == K_END) return lst_key(&s_lst, k);
    if (k->code == K_ESC) {
        ui_pop();
        return true;
    }
    int d = k->code == K_LEFT ? -1 : (k->code == K_RIGHT || k->code == K_OK || k->code == K_ENTER) ? 1 : 0;
    if (!d) return false;
    switch (s_lst.sel) {
    case S_AUTOLOCK: G.set.autolock_idx = (uint8_t)((G.set.autolock_idx + 5 + d) % 5); break;
    case S_BRIGHT:
        G.set.brightness = (uint8_t)CP_MIN(100, CP_MAX(10, G.set.brightness + d * 10));
        cp_plat_backlight(G.set.brightness);
        break;
    case S_CLICK: G.set.keyclick = !G.set.keyclick; break;
    case S_REVEAL: G.set.reveal_idx = (uint8_t)((G.set.reveal_idx + 3 + d) % 3); break;
    case S_CIPHER:
        G.set.cipher = G.set.cipher == CP_CIPHER_CHACHA20 ? CP_CIPHER_AES256_CBC : CP_CIPHER_CHACHA20;
        apply_cipher();
        break;
    default:
        if (k->code != K_OK && k->code != K_ENTER) return true;
        if (s_lst.sel == S_PIN) {
            if (!cp_qu_available())
                dlg_message("Quick unlock unavailable",
                            "This device has no provisioned eFuse HMAC key, so a short PIN cannot be protected. "
                            "Development units never emulate it in software.");
            else if (cp_qu_armed())
                dlg_confirm(3, "Disable PIN", "Disable quick unlock? The master password will be required.", false);
            else
                dlg_prompt(1, "Quick-unlock PIN",
                           "4-12 characters. Valid until power-off; 5 wrong attempts disable it.", true, CP_QU_PIN_MAX,
                           NULL);
        } else if (s_lst.sel == S_PHRASE) {
            dlg_prompt(4, "Anti-phishing phrase",
                       "Shown after every unlock. A counterfeit device cannot know it.", false, 64, G.ses.db.phrase);
        } else if (s_lst.sel == S_TIME) {
            dlg_prompt(5, "Date & time (UTC)", "Format: YYYY-MM-DD HH:MM", false, 20, NULL);
        } else if (s_lst.sel == S_WIFI || s_lst.sel == S_BT) {
            dlg_message("Radio disabled",
                        "Wi-Fi and Bluetooth are not initialised by this firmware build. The radio hardware "
                        "stays off; there is nothing to attack over the air.");
        }
        return true;
    }
    settings_save();
    return true;
}

screen_t SCR_SETTINGS = {.name = "settings",
                         .leave = settings_leave,
                         .render = settings_render,
                         .key = settings_key,
                         .result = settings_result,
                         .job_done = settings_job_done};

/* =============================================================== DATABASE */

enum { D_CHPW, D_RENAME, D_VERIFY, D_RESTORE, D_USB, D_ERASE, D_ROWS };
static lst_t db_lst = {.count = D_ROWS};
static tf_t db_cur, db_new;
static int db_verify_rc;

static const char *kdf_name(cp_kdf_type_t t)
{
    return t == CP_KDF_ARGON2D ? "Argon2d" : t == CP_KDF_ARGON2ID ? "Argon2id" : t == CP_KDF_AES ? "AES-KDF" : "?";
}

static void db_row(int i, int x, int y, int w, int h, bool sel)
{
    (void)w;
    static const char *const L[] = {"Change master password…", "Rename vault…",     "Verify vault integrity",
                                    "Restore previous version…", "Export / import (USB)…", "Erase vault…"};
    gfx_text(&CP_FONT_BODY, x + 12, y + (h - 20) / 2, L[i], i == D_ERASE ? C_BAD : (sel ? C_WHITE : C_TEXT));
}

static void db_render(void)
{
    ui_title("Database");
    cp_session_t *s = &G.ses;
    const cp_slot_info_t *si = s->vs.active >= 0 ? &s->vs.slot[s->vs.active] : NULL;
    uint32_t ne, ng;
    size_t ab;
    cp_db_stats(&s->db, &ne, &ng, &ab);
    char l1[96], l2[96], l3[192];
    snprintf(l1, sizeof(l1), "%lu entries, %lu groups, %lu KB in RAM", (unsigned long)ne, (unsigned long)ng,
             (unsigned long)(ab / 1024));
    if (s->kdf.type == CP_KDF_AES)
        snprintf(l2, sizeof(l2), "KDBX 4 / %s / AES-KDF %llu rounds", s->wopts.cipher == CP_CIPHER_CHACHA20 ? "ChaCha20" : "AES-256",
                 (unsigned long long)s->kdf.aes_rounds);
    else
        snprintf(l2, sizeof(l2), "KDBX 4 / %s / %s %lu MiB x%llu", s->wopts.cipher == CP_CIPHER_CHACHA20 ? "ChaCha20" : "AES-256",
                 kdf_name(s->kdf.type), (unsigned long)(s->kdf.memory >> 20), (unsigned long long)s->kdf.iterations);
    char bk[40] = "never";
    if (G.set.last_backup) {
        time_t tt = (time_t)G.set.last_backup;
        struct tm tm;
        gmtime_r(&tt, &tm);
        strftime(bk, sizeof(bk), "%Y-%m-%d", &tm);
    }
    snprintf(l3, sizeof(l3), "Version %llu, %s, previous copy: %s, backup: %s", si ? (unsigned long long)si->generation : 0ull,
             si && si->binding == CP_BIND_HMAC_EFUSE ? "device-bound" : "NOT device-bound",
             cp_vs_previous_slot(&s->vs) >= 0 ? "yes" : "no", bk);
    draw_panel(MARGIN, CT_Y + 6, CP_LCD_W - 2 * MARGIN, 74);
    gfx_text(&CP_FONT_SMALL, MARGIN + 8, CT_Y + 12, l1, C_TEXT);
    gfx_text(&CP_FONT_SMALL, MARGIN + 8, CT_Y + 32, l2, C_TEXT);
    gfx_text_clip(&CP_FONT_SMALL, MARGIN + 8, CT_Y + 52, l3, C_DIM, CP_LCD_W - MARGIN - 4);
    lst_draw(&db_lst, 0, CT_Y + 88, CP_LCD_W, CT_H - 90, 30, db_row);
    ui_hints("OK Select  ESC Back");
}

static int job_verify_pw(void *arg)
{
    (void)arg;
    uint8_t T[32];
    int rc = cp_vs_derive_t(&G.ses.vs, G.ses.vs.active, db_cur.buf, db_cur.len, T);
    if (!rc) rc = cp_ct_equal(T, G.ses.T, 32) ? CP_OK : CP_ERR_AUTH;
    cp_memzero(T, sizeof(T));
    return rc;
}

static int job_chpw(void *arg)
{
    (void)arg;
    return cp_session_change_password(&G.ses, db_new.buf, db_new.len, G.kdf_target_ms);
}

static int job_verify(void *arg)
{
    (void)arg;
    int rc = cp_vs_open(&G.ses.vs, G.ses.vs.active, G.ses.T, NULL);
    int prev = cp_vs_previous_slot(&G.ses.vs);
    db_verify_rc = CP_OK;
    if (!rc && prev >= 0 && cp_kdf_params_equal(&G.ses.vs.slot[prev].kdf, &G.ses.kdf))
        db_verify_rc = cp_vs_open(&G.ses.vs, prev, G.ses.T, NULL);
    return rc;
}

static int job_restore(void *arg)
{
    (void)arg;
    return cp_session_restore_previous(&G.ses);
}

static int job_reset(void *arg)
{
    (void)arg;
    return cp_session_factory_reset(&G.ses);
}

static void db_leave(void)
{
    tf_free(&db_cur);
    tf_free(&db_new);
}

static void db_result(int id, int v)
{
    size_t n;
    const char *t;
    switch (id) {
    case 1: /* current password */
        if (v != 1) break;
        t = dlg_prompt_text(&n);
        tf_free(&db_cur);
        tf_init(&db_cur, CP_MAX_MASTER_PW, true);
        tf_set(&db_cur, t, n);
        dlg_prompt_wipe();
        ui_job(job_verify_pw, NULL, JOB_VERIFY_PW, "Checking password…");
        break;
    case 2: /* new password */
        if (v != 1) break;
        t = dlg_prompt_text(&n);
        if (utf8_count(t, n) < 10 || cp_strength_bits(t, n) < 35) {
            ui_toast("Too weak: at least 10 characters / 35 bits", C_BAD);
            dlg_prompt_wipe();
            break;
        }
        tf_free(&db_new);
        tf_init(&db_new, CP_MAX_MASTER_PW, true);
        tf_set(&db_new, t, n);
        dlg_prompt(3, "Repeat new password", "Enter the new master password again", true, CP_MAX_MASTER_PW, NULL);
        break;
    case 3:
        if (v != 1) break;
        t = dlg_prompt_text(&n);
        if (n != db_new.len || !cp_ct_equal(t, db_new.buf, n)) {
            ui_toast("Passwords do not match", C_BAD);
            tf_free(&db_new);
        } else {
            ui_job(job_chpw, NULL, JOB_CHPW, "Re-encrypting vault…");
        }
        dlg_prompt_wipe();
        break;
    case 4: /* rename */
        if (v != 1) break;
        t = dlg_prompt_text(&n);
        if (n) {
            cp_db_set_str(&G.ses.db, &G.ses.db.name, t, n);
            cp_db_set_str(&G.ses.db, &G.ses.db.groups[0].name, t, n);
            G.ses.db.name_changed = cp_plat_unix_time();
            ui_save();
        }
        break;
    case 5:
        if (v == 1) ui_job(job_restore, NULL, JOB_RESTORE, "Restoring…");
        break;
    case 6: /* erase: typed confirmation */
        if (v != 1) break;
        t = dlg_prompt_text(&n);
        if (n == 5 && !memcmp(t, "ERASE", 5)) dlg_confirm(7, "Erase vault", "Last chance: permanently erase the vault on this device?", true);
        else ui_toast("Not erased (you must type ERASE)", C_WARN);
        break;
    case 7:
        if (v == 1) ui_job(job_reset, NULL, JOB_RESET, "Erasing…");
        break;
    default: break;
    }
}

static void db_job_done(uint32_t id, int rc)
{
    switch (id) {
    case JOB_VERIFY_PW:
        tf_free(&db_cur);
        if (rc) ui_error(rc);
        else dlg_prompt(2, "New master password", "At least 10 characters; a passphrase of 5+ words is best", true,
                        CP_MAX_MASTER_PW, NULL);
        break;
    case JOB_CHPW:
        tf_free(&db_new);
        if (rc) ui_error(rc);
        else ui_toast("Master password changed. Export a new backup.", C_OK);
        break;
    case JOB_VERIFY:
        if (rc) ui_toast("Current vault FAILED verification", C_BAD);
        else if (db_verify_rc) ui_toast("Current OK; previous copy damaged", C_WARN);
        else ui_toast("Vault verified: all checks passed", C_OK);
        break;
    case JOB_RESTORE:
        if (rc) ui_error(rc);
        else {
            ui_lock(NULL);
            ui_toast("Previous version restored. Unlock to continue.", C_OK);
        }
        break;
    case JOB_RESET:
        if (rc) ui_error(rc);
        clip_clear();
        ui_reset_to(&SCR_SETUP);
        break;
    case JOB_SAVE:
        if (rc) ui_error(rc);
        else ui_toast("Saved", C_OK);
        break;
    default: break;
    }
}

static bool db_key(const cp_key_t *k)
{
    if (lst_key(&db_lst, k)) return true;
    if (k->code == K_ESC) {
        ui_pop();
        return true;
    }
    if (k->code != K_OK && k->code != K_ENTER) return false;
    switch (db_lst.sel) {
    case D_CHPW: dlg_prompt(1, "Current password", "Confirm your current master password", true, CP_MAX_MASTER_PW, NULL); break;
    case D_RENAME: dlg_prompt(4, "Rename vault", "Vault name", false, 64, G.ses.db.name); break;
    case D_VERIFY: ui_job(job_verify, NULL, JOB_VERIFY, "Verifying…"); break;
    case D_RESTORE:
        if (cp_vs_previous_slot(&G.ses.vs) < 0) ui_toast("No previous version available", C_WARN);
        else dlg_confirm(5, "Restore previous version",
                         "Replace the current vault with the previous saved version? Changes since then are lost.", true);
        break;
    case D_USB: usb_open(); break;
    case D_ERASE:
        dlg_prompt(6, "Erase vault", "Type ERASE (capitals) to erase all entries on this device", false, 8, NULL);
        break;
    default: break;
    }
    return true;
}

screen_t SCR_DB = {.name = "database",
                   .leave = db_leave,
                   .render = db_render,
                   .key = db_key,
                   .result = db_result,
                   .job_done = db_job_done};

/* ================================================================== INFO */

static void info_line(int *y, const char *k, const char *v, uint16_t c)
{
    gfx_text(&CP_FONT_SMALL, MARGIN, *y, k, C_DIM);
    gfx_text_clip(&CP_FONT_SMALL, 200, *y, v, c, CP_LCD_W - MARGIN);
    *y += 19;
}

static void info_render(void)
{
    ui_title("Device information");
    cp_secinfo_t si;
    cp_plat_security_info(&si);
    int y = CT_Y + 6;
    char b[96];
    snprintf(b, sizeof(b), "CryptPass %s", CP_FW_VERSION_STR);
    info_line(&y, "Firmware", b, C_TEXT);
    info_line(&y, "Build", cp_plat_build_info(), C_TEXT);
    info_line(&y, "Chip", si.chip, C_TEXT);
    info_line(&y, "Secure boot", si.secure_boot ? "ENABLED" : "disabled", si.secure_boot ? C_OK : C_WARN);
    info_line(&y, "Flash encryption",
              si.flash_encryption ? (si.flash_enc_release ? "ENABLED (release)" : "enabled (development)") : "disabled",
              si.flash_enc_release ? C_OK : C_WARN);
    info_line(&y, "JTAG", si.jtag_disabled ? "disabled" : "ENABLED", si.jtag_disabled ? C_OK : C_WARN);
    info_line(&y, "ROM download mode", si.download_mode_secure ? "secure/disabled" : "OPEN", si.download_mode_secure ? C_OK : C_WARN);
    info_line(&y, "Device key (HMAC)", si.device_key_provisioned ? "provisioned" : "NOT provisioned",
              si.device_key_provisioned ? C_OK : C_WARN);
    info_line(&y, "NVS encryption", si.nvs_encrypted ? "enabled" : "disabled", si.nvs_encrypted ? C_OK : C_WARN);
    snprintf(b, sizeof(b), "%u", si.secure_version);
    info_line(&y, "Anti-rollback version", b, C_TEXT);
    info_line(&y, "Wi-Fi / Bluetooth", "not initialised (radio off)", C_OK);
    snprintf(b, sizeof(b), "%lu s", (unsigned long)(G.now / 1000));
    info_line(&y, "Uptime", b, C_TEXT);
    bool prod = si.secure_boot && si.flash_enc_release && si.jtag_disabled && si.download_mode_secure &&
                si.device_key_provisioned;
    if (!prod) {
        gfx_fill(0, CT_Y + CT_H - 26, CP_LCD_W, 26, C_BAD);
        gfx_text_center(&CP_FONT_BODY, CT_Y + CT_H - 23,
                        si.is_simulator ? "SIMULATOR - not a secure device" : "DEVELOPMENT UNIT - no real credentials",
                        C_WHITE);
    }
    ui_hints("ESC Back");
}

static bool info_key(const cp_key_t *k)
{
    if (k->code == K_ESC || k->code == K_OK) ui_pop();
    return true;
}

screen_t SCR_INFO = {.name = "info", .render = info_render, .key = info_key};

/* ================================================================ BATTERY */

static void batt_render(void)
{
    ui_title("Battery");
    const cp_power_info_t *p = &G.pwr;
    int y = CT_Y + 10;
    if (!p->valid) {
        gfx_text_center(&CP_FONT_BODY, y + 60, "Battery data unavailable", C_WARN);
        ui_hints("ESC Back");
        return;
    }
    char b[96];
    snprintf(b, sizeof(b), "%u%%", p->soc_pct);
    gfx_battery(MARGIN, y + 6, p->soc_pct, p->usb_present && p->chg != CP_CHG_DONE);
    gfx_text(&CP_FONT_LARGE, MARGIN + 60, y, b, C_TEXT);
    y += 44;
    static const char *const CHG[] = {"Not charging", "Pre-charge", "Charging", "Charged", "Charger fault"};
    snprintf(b, sizeof(b), "%s%s", p->usb_present ? "USB connected - " : "On battery - ", CHG[p->chg]);
    info_line(&y, "State", b, p->chg == CP_CHG_FAULT ? C_BAD : C_TEXT);
    snprintf(b, sizeof(b), "%u.%03u V", p->vbat_mv / 1000, p->vbat_mv % 1000);
    info_line(&y, "Voltage", b, C_TEXT);
    if (p->usb_present) {
        snprintf(b, sizeof(b), "%u mA", p->input_limit_ma);
        info_line(&y, "USB input limit", b, C_TEXT);
    }
    if (p->rate_pct_per_h < 0 && !p->usb_present) {
        unsigned hours = (unsigned)(p->soc_pct / (unsigned)(-p->rate_pct_per_h));
        snprintf(b, sizeof(b), "~%u h at current use", hours);
        info_line(&y, "Remaining", b, C_TEXT);
    } else if (p->rate_pct_per_h > 0) {
        snprintf(b, sizeof(b), "~%u min to full", (unsigned)((100 - p->soc_pct) * 60 / p->rate_pct_per_h));
        info_line(&y, "Charging", b, C_TEXT);
    }
    if (p->batt_temp_c10 != INT16_MIN) {
        snprintf(b, sizeof(b), "%d.%d C", p->batt_temp_c10 / 10, (p->batt_temp_c10 < 0 ? -p->batt_temp_c10 : p->batt_temp_c10) % 10);
        info_line(&y, "Battery temperature", b, G.act.warn_hot ? C_BAD : C_TEXT);
    }
    if (p->die_temp_c10 != INT16_MIN) {
        snprintf(b, sizeof(b), "%d.%d C", p->die_temp_c10 / 10, (p->die_temp_c10 < 0 ? -p->die_temp_c10 : p->die_temp_c10) % 10);
        info_line(&y, "Processor temperature", b, C_TEXT);
    }
    info_line(&y, "Charging allowed", G.act.charge_enable ? "yes" : "NO (too hot)", G.act.charge_enable ? C_TEXT : C_BAD);
    info_line(&y, "Firmware update", G.act.allow_update ? "allowed" : "blocked (<30%, not charging)",
              G.act.allow_update ? C_TEXT : C_WARN);
    ui_hints("ESC Back");
}

screen_t SCR_BATTERY = {.name = "battery", .render = batt_render, .key = info_key};
