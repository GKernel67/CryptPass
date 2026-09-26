/*
 * Entry detail, large field view, entry editor, notes editor.
 * SPDX-License-Identifier: Apache-2.0
 */
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "cp/secmem.h"
#include "ui_int.h"

#define S_(x) ((x) ? (x) : "")

/* Secret scratch buffer (internal RAM) used only while rendering/copying. */
#define SECRET_CAP 8192
static char *secret_buf(void)
{
    static char *b;
    if (!b) b = (char *)cp_secure_alloc(SECRET_CAP + 1);
    return b;
}

static void secret_wipe(void)
{
    char *b = secret_buf();
    if (b) cp_memzero(b, SECRET_CAP + 1);
}

static cp_entry_t *cur(void)
{
    if (G.entry < 0 || G.entry >= (int)G.ses.db.n_entries) return NULL;
    return &G.ses.db.entries[G.entry];
}

static void group_path(int g, char *out, size_t cap)
{
    out[0] = 0;
    int chain[CP_MAX_GROUP_DEPTH + 2], n = 0;
    while (g > 0 && n < (int)CP_ARRAY_LEN(chain)) {
        chain[n++] = g;
        g = G.ses.db.groups[g].parent;
    }
    size_t o = 0;
    for (int i = n - 1; i >= 0; i--) {
        int w = snprintf(out + o, cap - o, "%s%s", o ? " / " : "", S_(G.ses.db.groups[chain[i]].name));
        if (w < 0 || (size_t)w >= cap - o) break;
        o += (size_t)w;
    }
    if (!o) snprintf(out, cap, "(top level)");
}

static void fmt_time(int64_t t, char *out, size_t cap)
{
    if (t <= 0) {
        snprintf(out, cap, "unknown");
        return;
    }
    time_t tt = (time_t)t;
    struct tm tm;
    gmtime_r(&tt, &tm);
    strftime(out, cap, "%Y-%m-%d %H:%M UTC", &tm);
}

/* ================================================================= DETAIL */

/* rows: 0 user, 1 password, 2 url, 3 notes, 4 tags, 5.. custom, last modified */
enum { R_USER, R_PASS, R_URL, R_NOTES, R_TAGS, R_CUSTOM };
static lst_t d_lst;
static bool d_reveal;
static uint32_t d_reveal_until;
static int d_field; /* for field view */

static int rows_count(const cp_entry_t *e)
{
    return R_CUSTOM + e->n_fields + 1;
}

static const char *row_label(const cp_entry_t *e, int r)
{
    static const char *const L[] = {"Username", "Password", "URL", "Notes", "Tags"};
    if (r < R_CUSTOM) return L[r];
    if (r - R_CUSTOM < e->n_fields) return e->fields[r - R_CUSTOM].key;
    return "Modified";
}

static bool row_protected(const cp_entry_t *e, int r)
{
    if (r == R_PASS) return true;
    if (r >= R_CUSTOM && r - R_CUSTOM < e->n_fields) return e->fields[r - R_CUSTOM].is_protected;
    return false;
}

/* Get field value: plain pointer, or decrypt protected into secret buffer. */
static int row_value(const cp_entry_t *e, int r, const char **out)
{
    char *b = secret_buf();
    if (!b) return CP_ERR_NOMEM;
    switch (r) {
    case R_USER: *out = S_(e->user); return (int)strlen(*out);
    case R_URL: *out = S_(e->url); return (int)strlen(*out);
    case R_TAGS: *out = S_(e->tags); return (int)strlen(*out);
    case R_PASS: {
        int n = cp_db_pstr_get(&G.ses.db, &e->pass, b, SECRET_CAP + 1);
        *out = b;
        return n;
    }
    case R_NOTES: {
        int n = cp_db_pstr_get(&G.ses.db, &e->notes, b, SECRET_CAP + 1);
        *out = b;
        return n;
    }
    default:
        break;
    }
    if (r - R_CUSTOM < e->n_fields) {
        const cp_field_t *f = &e->fields[r - R_CUSTOM];
        if (!f->is_protected) {
            *out = S_(f->plain);
            return (int)strlen(*out);
        }
        int n = cp_db_pstr_get(&G.ses.db, &f->prot, b, SECRET_CAP + 1);
        *out = b;
        return n;
    }
    *out = "";
    return 0;
}

static void detail_row(int i, int x, int y, int w, int h, bool sel)
{
    const cp_entry_t *e = cur();
    if (!e) return;
    gfx_text(&CP_FONT_SMALL, x + 10, y + (h - 16) / 2, row_label(e, i), sel ? C_WHITE : C_DIM);
    int vx = x + 120;
    uint16_t c = sel ? C_WHITE : C_TEXT;
    if (i == rows_count(e) - 1) {
        char t[40];
        fmt_time(e->times.modified, t, sizeof(t));
        gfx_text(&CP_FONT_SMALL, vx, y + (h - 16) / 2, t, C_DIM);
        return;
    }
    const char *v;
    int n = row_value(e, i, &v);
    if (n < 0) return;
    if (row_protected(e, i) && !d_reveal) {
        gfx_text(&CP_FONT_BODY, vx, y + (h - 20) / 2, n ? "••••••••••••" : "(empty)", n ? c : C_DIM);
    } else if (i == R_NOTES && n) {
        /* first line + line count */
        const char *nl = memchr(v, '\n', (size_t)n);
        size_t first = nl ? (size_t)(nl - v) : (size_t)n;
        int lines = 1;
        for (int k = 0; k < n; k++) lines += v[k] == '\n';
        gfx_text_n(&CP_FONT_BODY, vx, y + (h - 20) / 2, v, first, c, x + w - 80);
        if (lines > 1) {
            char m[24];
            snprintf(m, sizeof(m), "+%d lines", lines - 1);
            gfx_text(&CP_FONT_SMALL, x + w - 76, y + (h - 16) / 2, m, C_DIM);
        }
    } else {
        gfx_text_n(&CP_FONT_BODY, vx, y + (h - 20) / 2, n ? v : "(empty)", n ? (size_t)n : 7, n ? c : C_DIM, x + w - 10);
    }
    secret_wipe();
}

static void detail_enter(void)
{
    memset(&d_lst, 0, sizeof(d_lst));
    d_reveal = false;
}

static void detail_leave(void)
{
    d_reveal = false;
    secret_wipe();
}

static void detail_render(void)
{
    cp_entry_t *e = cur();
    if (!e) {
        ui_pop();
        return;
    }
    ui_title("Entry");
    int y = CT_Y + 6;
    bool fav = cp_db_entry_is_favorite(e);
    gfx_icon(fav ? ICON_STAR : ICON_KEY, MARGIN, y + 6, fav ? C_WARN : C_ACCENT);
    gfx_text_clip(&CP_FONT_LARGE, MARGIN + 24, y, e->title && *e->title ? e->title : "(untitled)", C_TEXT,
                  CP_LCD_W - MARGIN);
    char gp[128];
    group_path(e->group, gp, sizeof(gp));
    gfx_text_clip(&CP_FONT_SMALL, MARGIN + 24, y + 30, gp, C_DIM, CP_LCD_W - MARGIN);
    gfx_hline(0, y + 50, CP_LCD_W, C_LINE);
    d_lst.count = rows_count(e);
    lst_draw(&d_lst, 0, y + 52, CP_LCD_W, CT_H - 58, 28, detail_row);
    if (d_reveal) {
        uint32_t left = (d_reveal_until - G.now) / 1000;
        char t[48];
        snprintf(t, sizeof(t), "Visible %lus", (unsigned long)left + 1);
        gfx_text(&CP_FONT_SMALL, CP_LCD_W - 110, y + 30, t, C_WARN);
    }
    ui_hints("S Show  U/P Copy user/pass  C Copy  OK View  E Edit  F Fav  MENU More");
}

static const char *const DETAIL_ACTIONS[] = {"View field (large)", "Show / hide secrets", "Copy username",
                                             "Copy password",      "Copy selected field", "Edit entry",
                                             "Toggle favorite",    "Move to group…",    "Delete entry",
                                             "Type via USB keyboard (not in this build)"};

static void copy_row(int r)
{
    cp_entry_t *e = cur();
    if (!e || r >= rows_count(e) - 1) return;
    const char *v;
    int n = row_value(e, r, &v);
    if (n <= 0) {
        ui_toast("Field is empty", C_DIM);
    } else {
        clip_set(row_label(e, r), v, (size_t)n);
    }
    secret_wipe();
}

static void detail_action(int a)
{
    cp_entry_t *e = cur();
    if (!e) return;
    switch (a) {
    case 0: field_open(d_lst.sel); break;
    case 1:
        d_reveal = !d_reveal;
        d_reveal_until = G.now + REVEAL_S[G.set.reveal_idx] * 1000u;
        break;
    case 2: copy_row(R_USER); break;
    case 3: copy_row(R_PASS); break;
    case 4: copy_row(d_lst.sel); break;
    case 5: edit_open(G.entry, e->group); break;
    case 6:
        cp_db_entry_set_favorite(&G.ses.db, e, !cp_db_entry_is_favorite(e));
        ui_save();
        break;
    case 7: dlg_group(2, e->group); break;
    case 8: dlg_confirm(3, "Delete entry", "Delete this entry permanently? (The previous vault version keeps it until the next save.)", true); break;
    case 9:
        ui_toast("USB HID typing is not implemented in this firmware", C_WARN);
        break;
    default: break;
    }
}

static void detail_result(int id, int v)
{
    cp_entry_t *e = cur();
    if (id == 1 && v >= 0) detail_action(v);
    else if (id == 2 && v >= 0 && e) {
        cp_db_entry_move(&G.ses.db, G.entry, v);
        ui_save();
    } else if (id == 3 && v == 1 && e) {
        int rc = cp_db_entry_delete(&G.ses.db, G.entry);
        G.entry = -1;
        if (rc) ui_error(rc);
        else ui_save();
    }
}

static void detail_job_done(uint32_t id, int rc)
{
    if (id != JOB_SAVE) return;
    if (rc) ui_error(rc);
    else ui_toast("Saved", C_OK);
    if (!cur()) ui_pop();
}

static bool detail_key(const cp_key_t *k)
{
    if (lst_key(&d_lst, k)) return true;
    if (k->code == K_ESC) {
        ui_pop();
        return true;
    }
    if (k->code == K_OK || k->code == K_ENTER) {
        detail_action(0);
        return true;
    }
    if (k->code == K_MENU) {
        dlg_choose(1, "Entry actions", DETAIL_ACTIONS, (int)CP_ARRAY_LEN(DETAIL_ACTIONS), 0);
        return true;
    }
    if (k->code == K_DEL) {
        detail_action(8);
        return true;
    }
    if (k->code != K_CHAR) return false;
    switch (k->ch) {
    case 's': case 'S': detail_action(1); break;
    case 'u': case 'U': detail_action(2); break;
    case 'p': case 'P': detail_action(3); break;
    case 'c': case 'C': detail_action(4); break;
    case 'e': case 'E': detail_action(5); break;
    case 'f': case 'F': detail_action(6); break;
    case 'm': case 'M': detail_action(7); break;
    default: return false;
    }
    return true;
}

static void detail_tick(uint32_t now)
{
    if (d_reveal) {
        if ((int32_t)(d_reveal_until - now) <= 0) d_reveal = false;
        ui_redraw();
    }
}

screen_t SCR_ENTRY = {.name = "entry",
                      .enter = detail_enter,
                      .leave = detail_leave,
                      .render = detail_render,
                      .key = detail_key,
                      .result = detail_result,
                      .job_done = detail_job_done,
                      .tick = detail_tick,
                      .secret = true};

/* ============================================================= FIELD VIEW */

static uint32_t f_until;

void field_open(int field)
{
    d_field = field;
    ui_push(&SCR_FIELD);
}

static void field_enter(void)
{
    f_until = G.now + REVEAL_S[G.set.reveal_idx] * 1000u;
}

static void field_render(void)
{
    cp_entry_t *e = cur();
    if (!e || d_field >= rows_count(e) - 1) {
        ui_pop();
        return;
    }
    ui_title(S_(e->title));
    gfx_text(&CP_FONT_BODY, MARGIN, CT_Y + 8, row_label(e, d_field), C_DIM);
    const char *v;
    int n = row_value(e, d_field, &v);
    if (n < 0) return;
    int y = CT_Y + 40;
    if (d_field == R_PASS || row_protected(e, d_field)) {
        draw_password_grouped(v, (size_t)n, MARGIN, y, CP_LCD_W - 2 * MARGIN, &CP_FONT_LARGE);
        char info[64];
        snprintf(info, sizeof(info), "%u characters", (unsigned)utf8_count(v, (size_t)n));
        gfx_text(&CP_FONT_SMALL, MARGIN, CT_Y + CT_H - 64, info, C_DIM);
        draw_strength(MARGIN, CT_Y + CT_H - 44, CP_LCD_W - 2 * MARGIN, v, (size_t)n);
    } else {
        /* wrap in body font */
        int cols = (CP_LCD_W - 2 * MARGIN) / CP_FONT_BODY.w, line = 0, col = 0;
        const char *p = v, *end = v + n;
        while (p < end && line < 10) {
            uint32_t cp = utf8_next(&p, end);
            if (cp == '\n' || col >= cols) {
                line++;
                col = 0;
                if (cp == '\n') continue;
            }
            gfx_glyph(&CP_FONT_BODY, MARGIN + col * CP_FONT_BODY.w, y + line * 22, cp, C_TEXT);
            col++;
        }
    }
    secret_wipe();
    if (row_protected(e, d_field)) {
        int32_t left = (int32_t)(f_until - G.now);
        int w = (int)((int64_t)(CP_LCD_W - 2 * MARGIN) * (left > 0 ? left : 0) / (REVEAL_S[G.set.reveal_idx] * 1000));
        gfx_fill(MARGIN, CT_Y + CT_H - 10, w, 3, C_WARN);
    }
    ui_hints("C Copy  ESC Back  (auto-hides)");
}

static bool field_key(const cp_key_t *k)
{
    if (k->code == K_ESC || k->code == K_OK || k->code == K_ENTER) ui_pop();
    else if (k->code == K_CHAR && (k->ch == 'c' || k->ch == 'C')) copy_row(d_field);
    return true;
}

static void field_tick(uint32_t now)
{
    cp_entry_t *e = cur();
    if (e && row_protected(e, d_field)) {
        if ((int32_t)(f_until - now) <= 0) ui_pop();
        else ui_redraw();
    }
}

screen_t SCR_FIELD = {.name = "field",
                      .enter = field_enter,
                      .render = field_render,
                      .key = field_key,
                      .tick = field_tick,
                      .secret = true};

/* =================================================================== EDIT */

enum { F_TITLE, F_USER, F_PASS, F_URL, F_TAGS, F_NOTES, F_GROUP, F_SAVE, F_CANCEL, F_COUNT };
static const char *const F_LABEL[F_COUNT] = {"Title", "Username", "Password", "URL", "Tags", "Notes", "Group", "", ""};
static tf_t e_tf[F_NOTES + 1];
static int e_focus, e_entry, e_group;
static bool e_dirty;

void edit_open(int entry_idx, int group)
{
    e_entry = entry_idx;
    e_group = group;
    ui_push(&SCR_EDIT);
}

static void edit_enter(void)
{
    static const uint16_t caps[F_NOTES + 1] = {256, 256, 256, 1024, 256, SECRET_CAP};
    for (int i = 0; i <= F_NOTES; i++) tf_init(&e_tf[i], caps[i], i == F_PASS);
    e_tf[F_NOTES].multiline = true;
    e_focus = F_TITLE;
    e_dirty = false;
    if (e_entry >= 0 && e_entry < (int)G.ses.db.n_entries) {
        cp_entry_t *e = &G.ses.db.entries[e_entry];
        tf_set(&e_tf[F_TITLE], S_(e->title), strlen(S_(e->title)));
        tf_set(&e_tf[F_USER], S_(e->user), strlen(S_(e->user)));
        tf_set(&e_tf[F_URL], S_(e->url), strlen(S_(e->url)));
        tf_set(&e_tf[F_TAGS], S_(e->tags), strlen(S_(e->tags)));
        char *b = secret_buf();
        if (b) {
            int n = cp_db_pstr_get(&G.ses.db, &e->pass, b, SECRET_CAP + 1);
            if (n > 0) tf_set(&e_tf[F_PASS], b, (size_t)n);
            n = cp_db_pstr_get(&G.ses.db, &e->notes, b, SECRET_CAP + 1);
            if (n > 0) tf_set(&e_tf[F_NOTES], b, (size_t)n);
            secret_wipe();
        }
        e_group = e->group;
    } else if (G.ses.db.default_user && *G.ses.db.default_user) {
        tf_set(&e_tf[F_USER], G.ses.db.default_user, strlen(G.ses.db.default_user));
    }
}

static void edit_leave(void)
{
    for (int i = 0; i <= F_NOTES; i++) tf_free(&e_tf[i]);
    gen_discard();
}

static void edit_resume(void)
{
    char *b = secret_buf();
    if (b && gen_take(b, SECRET_CAP)) {
        tf_set(&e_tf[F_PASS], b, strlen(b));
        e_dirty = true;
        secret_wipe();
    }
}

static void edit_render(void)
{
    ui_title(e_entry >= 0 ? "Edit entry" : "New entry");
    int y = CT_Y + 2, rh = 30;
    for (int i = 0; i < F_COUNT; i++) {
        int ry = y + i * rh;
        bool f = i == e_focus;
        if (i == F_SAVE || i == F_CANCEL) {
            const char *t = i == F_SAVE ? "Save" : "Cancel";
            int bx = i == F_SAVE ? 120 : 250;
            int by = y + F_SAVE * rh + 2;
            gfx_fill(bx, by, 110, 26, f ? (i == F_SAVE ? C_OK : C_BAD) : C_PANEL);
            gfx_rect(bx, by, 110, 26, i == F_SAVE ? C_OK : C_LINE);
            gfx_text(&CP_FONT_BODY, bx + (110 - gfx_text_width(&CP_FONT_BODY, t)) / 2, by + 3, t, C_TEXT);
            continue;
        }
        gfx_text(&CP_FONT_SMALL, MARGIN, ry + 7, F_LABEL[i], f ? C_ACCENT : C_DIM);
        int fx = 100, fw = CP_LCD_W - fx - MARGIN;
        if (i == F_GROUP) {
            char gp[96];
            group_path(e_group, gp, sizeof(gp));
            gfx_fill(fx, ry + 2, fw, 26, f ? C_PANEL : C_BG);
            gfx_rect(fx, ry + 2, fw, 26, f ? C_ACCENT : C_LINE);
            gfx_icon(ICON_FOLDER, fx + 6, ry + 7, C_WARN);
            gfx_text_clip(&CP_FONT_BODY, fx + 28, ry + 5, gp, C_TEXT, fx + fw - 6);
        } else if (i == F_NOTES) {
            /* one-line preview; OK opens the full notes editor */
            gfx_fill(fx, ry + 2, fw, 26, f ? C_PANEL : C_BG);
            gfx_rect(fx, ry + 2, fw, 26, f ? C_ACCENT : C_LINE);
            const tf_t *t = &e_tf[F_NOTES];
            const char *nl = t->buf ? memchr(t->buf, '\n', t->len) : NULL;
            size_t n = nl ? (size_t)(nl - t->buf) : t->len;
            gfx_text_n(&CP_FONT_BODY, fx + 6, ry + 5, t->buf ? t->buf : "", n, C_TEXT, fx + fw - 40);
            gfx_text(&CP_FONT_SMALL, fx + fw - 34, ry + 7, "OK…", C_DIM);
        } else {
            tf_draw(&e_tf[i], fx, ry + 2, fw, 26, f, &CP_FONT_BODY);
        }
    }
    if (e_focus == F_PASS) ui_hints("MENU Generate/show/paste  SYM Symbols  UP/DOWN Field");
    else ui_hints("UP/DOWN Field  OK Next  MENU Actions  SYM Symbols  ESC Cancel");
}

static int apply_edit(void)
{
    cp_db_t *db = &G.ses.db;
    int idx = e_entry;
    if (idx < 0) CP_TRY(cp_db_entry_add(db, e_group, &idx));
    cp_entry_t *e = &db->entries[idx];
    CP_TRY(cp_db_set_str(db, &e->title, e_tf[F_TITLE].buf, e_tf[F_TITLE].len));
    CP_TRY(cp_db_set_str(db, &e->user, e_tf[F_USER].buf, e_tf[F_USER].len));
    CP_TRY(cp_db_set_str(db, &e->url, e_tf[F_URL].buf, e_tf[F_URL].len));
    CP_TRY(cp_db_set_str(db, &e->tags, e_tf[F_TAGS].buf, e_tf[F_TAGS].len));
    CP_TRY(cp_db_pstr_set(db, &e->pass, e_tf[F_PASS].buf, e_tf[F_PASS].len));
    CP_TRY(cp_db_pstr_set(db, &e->notes, e_tf[F_NOTES].buf, e_tf[F_NOTES].len));
    CP_TRY(cp_db_entry_move(db, idx, e_group));
    cp_db_touch(db, &e->times);
    G.entry = idx;
    e_entry = idx;
    return CP_OK;
}

static const char *const EDIT_ACTIONS[] = {"Generate password", "Show / hide password", "Paste clipboard here",
                                           "Clear field", "Save", "Discard changes"};

static void edit_do_save(void)
{
    if (e_tf[F_TITLE].len == 0) {
        ui_toast("Title is required", C_BAD);
        e_focus = F_TITLE;
        return;
    }
    int rc = apply_edit();
    if (rc) {
        ui_error(rc);
        return;
    }
    ui_save();
}

static void edit_result(int id, int v)
{
    if (id == 1) {
        tf_t *t = e_focus <= F_NOTES ? &e_tf[e_focus] : NULL;
        switch (v) {
        case 0: gen_open(true); break;
        case 1: e_tf[F_PASS].reveal = !e_tf[F_PASS].reveal; break;
        case 2:
            if (t && G.clip_len) {
                const char *p = G.clip, *end = G.clip + G.clip_len;
                while (p < end) tf_insert(t, utf8_next(&p, end));
                e_dirty = true;
            } else {
                ui_toast(G.clip_len ? "Select a text field first" : "Clipboard is empty", C_DIM);
            }
            break;
        case 3:
            if (t) tf_clear(t), e_dirty = true;
            break;
        case 4: edit_do_save(); break;
        case 5: ui_pop(); break;
        default: break;
        }
    } else if (id == 2 && v >= 0) {
        e_group = v;
        e_dirty = true;
    } else if (id == 3 && v == 1) {
        ui_pop();
    } else if (id == 4 && v > 0 && e_focus <= F_NOTES) {
        tf_insert(&e_tf[e_focus], (uint32_t)v);
        e_dirty = true;
    }
}

static void edit_job_done(uint32_t id, int rc)
{
    if (id != JOB_SAVE) return;
    if (rc) {
        ui_error(rc);
        return;
    }
    bool is_new = G.ses.db.n_entries && G.entry >= 0 && ui_top() == &SCR_EDIT;
    (void)is_new;
    ui_pop(); /* back to detail or list */
    if (ui_top() != &SCR_ENTRY) ui_push(&SCR_ENTRY);
    ui_toast("Saved", C_OK);
}

static bool edit_key(const cp_key_t *k)
{
    switch (k->code) {
    case K_UP: e_focus = (e_focus + F_COUNT - 1) % F_COUNT; return true;
    case K_DOWN: e_focus = (e_focus + 1) % F_COUNT; return true;
    case K_MENU: dlg_choose(1, "Edit actions", EDIT_ACTIONS, (int)CP_ARRAY_LEN(EDIT_ACTIONS), 0); return true;
    case K_SYM: dlg_symbols(4); return true;
    case K_ESC:
        if (e_dirty) dlg_confirm(3, "Discard changes?", "Your changes to this entry will be lost.", true);
        else ui_pop();
        return true;
    case K_OK:
    case K_ENTER:
        if (e_focus == F_SAVE) edit_do_save();
        else if (e_focus == F_CANCEL) edit_key(&(cp_key_t){.code = K_ESC});
        else if (e_focus == F_GROUP) dlg_group(2, e_group);
        else if (e_focus == F_NOTES) ui_push(&SCR_NOTES_EDIT);
        else e_focus++;
        return true;
    default: break;
    }
    if (e_focus <= F_NOTES && e_focus != F_NOTES) {
        if (tf_key(&e_tf[e_focus], k)) {
            e_dirty = true;
            return true;
        }
    }
    return false;
}

screen_t SCR_EDIT = {.name = "edit",
                     .enter = edit_enter,
                     .leave = edit_leave,
                     .resume = edit_resume,
                     .render = edit_render,
                     .key = edit_key,
                     .result = edit_result,
                     .job_done = edit_job_done,
                     .secret = true};

/* ============================================================ NOTES EDITOR */

static void notes_render(void)
{
    ui_title("Notes");
    tf_draw(&e_tf[F_NOTES], MARGIN, CT_Y + 6, CP_LCD_W - 2 * MARGIN, CT_H - 12, true, &CP_FONT_BODY);
    ui_hints("ENTER New line  OK Done  SYM Symbols  FN+DEL Clear");
}

static void notes_result(int id, int v)
{
    (void)id;
    if (v > 0) tf_insert(&e_tf[F_NOTES], (uint32_t)v);
}

static bool notes_key(const cp_key_t *k)
{
    if (k->code == K_OK || k->code == K_ESC) {
        ui_pop();
        return true;
    }
    if (k->code == K_SYM) {
        dlg_symbols(1);
        return true;
    }
    if (k->code == K_UP || k->code == K_DOWN) return true;
    if (tf_key(&e_tf[F_NOTES], k)) e_dirty = true;
    return true;
}

screen_t SCR_NOTES_EDIT = {
    .name = "notes", .render = notes_render, .key = notes_key, .result = notes_result, .secret = true};
