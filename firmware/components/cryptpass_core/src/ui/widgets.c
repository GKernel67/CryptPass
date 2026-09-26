/*
 * Widgets: list, text field, password rendering, strength bar, dialogs.
 * SPDX-License-Identifier: Apache-2.0
 */
#include <stdio.h>
#include <string.h>

#include "cp/pwgen.h"
#include "cp/secmem.h"
#include "ui_int.h"

/* ==================================================================== list */

void lst_fix(lst_t *l)
{
    if (l->count <= 0) {
        l->sel = l->top = 0;
        return;
    }
    if (l->sel >= l->count) l->sel = l->count - 1;
    if (l->sel < 0) l->sel = 0;
    if (l->rows < 1) l->rows = 1;
    if (l->sel < l->top) l->top = l->sel;
    if (l->sel >= l->top + l->rows) l->top = l->sel - l->rows + 1;
    if (l->top > l->count - l->rows) l->top = CP_MAX(0, l->count - l->rows);
}

bool lst_key(lst_t *l, const cp_key_t *k)
{
    switch (k->code) {
    case K_UP: l->sel = l->sel > 0 ? l->sel - 1 : l->count - 1; break;
    case K_DOWN: l->sel = l->sel < l->count - 1 ? l->sel + 1 : 0; break;
    case K_PGUP: l->sel -= l->rows; break;
    case K_PGDN: l->sel += l->rows; break;
    case K_HOME: l->sel = 0; break;
    case K_END: l->sel = l->count - 1; break;
    default: return false;
    }
    lst_fix(l);
    return true;
}

void lst_draw(lst_t *l, int x, int y, int w, int h, int row_h, row_fn row)
{
    l->rows = h / row_h;
    lst_fix(l);
    for (int r = 0; r < l->rows && l->top + r < l->count; r++) {
        int i = l->top + r;
        bool sel = i == l->sel;
        if (sel) gfx_fill(x, y + r * row_h, w, row_h, C_SEL);
        row(i, x, y + r * row_h, w, row_h, sel);
    }
    /* scrollbar */
    if (l->count > l->rows) {
        int bh = CP_MAX(12, h * l->rows / l->count);
        int by = y + (h - bh) * l->top / CP_MAX(1, l->count - l->rows);
        gfx_fill(x + w - 4, y, 3, h, C_PANEL);
        gfx_fill(x + w - 4, by, 3, bh, C_DIM);
    }
}

/* ============================================================== text field */

bool tf_init(tf_t *t, uint16_t cap, bool masked)
{
    memset(t, 0, sizeof(*t));
    t->buf = (char *)cp_secure_alloc((size_t)cap + 1);
    if (!t->buf) return false;
    t->cap = cap;
    t->masked = masked;
    return true;
}

void tf_free(tf_t *t)
{
    if (t->buf) cp_secure_free(t->buf);
    memset(t, 0, sizeof(*t));
}

void tf_set(tf_t *t, const char *s, size_t n)
{
    if (!t->buf) return;
    size_t orig = n;
    if (n > t->cap) n = t->cap;
    /* do not cut a UTF-8 sequence */
    while (n > 0 && n < orig && (((unsigned char)s[n]) & 0xC0) == 0x80) n--;
    cp_memzero(t->buf, (size_t)t->cap + 1);
    memcpy(t->buf, s, n);
    t->len = t->cur = (uint16_t)n;
}

void tf_clear(tf_t *t)
{
    if (t->buf) cp_memzero(t->buf, (size_t)t->cap + 1);
    t->len = t->cur = 0;
}

void tf_insert(tf_t *t, uint32_t cp)
{
    char enc[4];
    size_t n = utf8_encode(cp, enc);
    if (!t->buf || t->len + n > t->cap) return;
    memmove(t->buf + t->cur + n, t->buf + t->cur, t->len - t->cur);
    memcpy(t->buf + t->cur, enc, n);
    t->len = (uint16_t)(t->len + n);
    t->cur = (uint16_t)(t->cur + n);
    t->buf[t->len] = 0;
}

static size_t next_len(const tf_t *t)
{
    if (t->cur >= t->len) return 0;
    const char *p = t->buf + t->cur;
    utf8_next(&p, t->buf + t->len);
    return (size_t)(p - (t->buf + t->cur));
}

bool tf_key(tf_t *t, const cp_key_t *k)
{
    switch (k->code) {
    case K_CHAR: tf_insert(t, k->ch); return true;
    case K_ENTER:
        if (!t->multiline) return false;
        tf_insert(t, '\n');
        return true;
    case K_DEL: {
        size_t n = utf8_prev_len(t->buf, t->cur);
        if (!n) return true;
        memmove(t->buf + t->cur - n, t->buf + t->cur, t->len - t->cur);
        t->len = (uint16_t)(t->len - n);
        t->cur = (uint16_t)(t->cur - n);
        cp_memzero(t->buf + t->len, n);
        return true;
    }
    case K_CLEAR: tf_clear(t); return true;
    case K_LEFT: t->cur = (uint16_t)(t->cur - utf8_prev_len(t->buf, t->cur)); return true;
    case K_RIGHT: t->cur = (uint16_t)(t->cur + next_len(t)); return true;
    case K_HOME: t->cur = 0; return true;
    case K_END: t->cur = t->len; return true;
    default: return false;
    }
}

void tf_draw(const tf_t *t, int x, int y, int w, int h, bool focused, const cp_font_t *f)
{
    gfx_fill(x, y, w, h, focused ? C_PANEL : C_BG);
    gfx_rect(x, y, w, h, focused ? C_ACCENT : C_LINE);
    if (!t->buf) return;
    int cols = (w - 12) / f->w;
    if (cols < 1) return;
    if (!t->multiline) {
        size_t n_cp = utf8_count(t->buf, t->len), cur_cp = utf8_count(t->buf, t->cur);
        size_t first = 0;
        if (cur_cp >= (size_t)cols) first = cur_cp - (size_t)cols + 1;
        (void)n_cp;
        int tx = x + 6, ty = y + (h - f->h) / 2;
        const char *p = t->buf, *e = t->buf + t->len;
        size_t i = 0;
        int cx = tx;
        while (p < e) {
            uint32_t cp = utf8_next(&p, e);
            if (i >= first && i < first + (size_t)cols) {
                if (i == cur_cp && focused) cx = tx;
                gfx_glyph(f, tx, ty, (t->masked && !t->reveal) ? 0x2022 : cp, C_TEXT);
                tx += f->w;
            }
            i++;
        }
        if (cur_cp >= i) cx = tx;
        if (focused) gfx_fill(cx, ty + 1, 2, f->h - 2, C_ACCENT);
        return;
    }
    /* multi-line: wrap at `cols`, show the lines around the cursor */
    int rows = (h - 8) / f->h;
    if (rows < 1) return;
    int line = 0, col = 0, cur_line = 0, cur_col = 0;
    const char *p = t->buf, *e = t->buf + t->len;
    /* first pass: find cursor line */
    while (p <= e) {
        if ((size_t)(p - t->buf) == t->cur) {
            cur_line = line;
            cur_col = col;
        }
        if (p == e) break;
        uint32_t cp = utf8_next(&p, e);
        if (cp == '\n' || col + 1 > cols) {
            line++;
            col = (cp == '\n') ? 0 : 1;
        } else {
            col++;
        }
    }
    int first = cur_line >= rows ? cur_line - rows + 1 : 0;
    p = t->buf;
    line = col = 0;
    while (p < e) {
        uint32_t cp = utf8_next(&p, e);
        bool nl = cp == '\n';
        if (!nl && col + 1 > cols) {
            line++;
            col = 0;
        }
        if (line >= first && line < first + rows && !nl)
            gfx_glyph(f, x + 6 + col * f->w, y + 4 + (line - first) * f->h, (t->masked && !t->reveal) ? 0x2022 : cp,
                      C_TEXT);
        if (nl) {
            line++;
            col = 0;
        } else {
            col++;
        }
    }
    if (focused && cur_line >= first && cur_line < first + rows)
        gfx_fill(x + 6 + cur_col * f->w, y + 4 + (cur_line - first) * f->h + 1, 2, f->h - 2, C_ACCENT);
}

/* ========================================================== secret display */

void draw_password_grouped(const char *pw, size_t n, int x, int y, int w, const cp_font_t *f)
{
    int cols = w / f->w;
    int cx = 0, row = 0, in_group = 0;
    const char *p = pw, *e = pw + n;
    while (p < e) {
        uint32_t cp = utf8_next(&p, e);
        if (in_group == 4) {
            in_group = 0;
            cx++;
        }
        if (cx >= cols) {
            cx = 0;
            row++;
        }
        uint16_t c = C_TEXT;
        if (cp >= '0' && cp <= '9') c = C_ACCENT;
        else if (cp >= 'a' && cp <= 'z') c = RGB(0xC9, 0xD1, 0xD9);
        else if (cp >= 'A' && cp <= 'Z') c = C_WHITE;
        else c = C_WARN;
        if (cp == ' ') {
            gfx_fill(x + cx * f->w + 2, y + row * (f->h + 4) + f->h - 3, f->w - 4, 2, C_DIM); /* visible space */
        } else {
            gfx_glyph(f, x + cx * f->w, y + row * (f->h + 4), cp, c);
        }
        cx++;
        in_group++;
    }
}

void draw_strength(int x, int y, int w, const char *pw, size_t n)
{
    int bits = cp_strength_bits(pw, n);
    cp_strength_t r = cp_strength_rating(bits);
    static const uint16_t col[] = {C_BAD, C_BAD, C_WARN, C_OK, C_OK};
    int fill = bits * w / 128;
    if (fill > w) fill = w;
    gfx_fill(x, y, w, 6, C_LINE);
    gfx_fill(x, y, fill, 6, col[r]);
    char s[64];
    snprintf(s, sizeof(s), "%s ~%d bits (estimate)", cp_strength_label(r), bits);
    gfx_text(&CP_FONT_SMALL, x, y + 9, s, col[r]);
}

void draw_panel(int x, int y, int w, int h)
{
    gfx_fill(x, y, w, h, C_PANEL);
    gfx_rect(x, y, w, h, C_LINE);
}

/* ================================================================ dialogs */

static int d_id;
static screen_t *d_owner;
static char d_title[48];
static char d_msg[256];
static bool d_danger;

static void d_return(int value)
{
    screen_t *owner = d_owner;
    int id = d_id;
    ui_pop();
    if (owner && owner->result) owner->result(id, value);
}

static void wrap_text(const char *msg, int x, int y, int w, const cp_font_t *f, uint16_t c)
{
    int cols = w / f->w;
    const char *p = msg;
    int line = 0;
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t seg = nl ? (size_t)(nl - p) : strlen(p);
        while (seg > 0) {
            size_t take = seg;
            if (utf8_count(p, take) > (size_t)cols) {
                /* break at last space within cols */
                size_t bytes = 0, cps = 0, last_space = 0;
                const char *q = p;
                while (cps < (size_t)cols && q < p + seg) {
                    if (*q == ' ') last_space = (size_t)(q - p);
                    utf8_next(&q, p + seg);
                    cps++;
                }
                bytes = (size_t)(q - p);
                take = last_space ? last_space : bytes;
            }
            gfx_text_n(f, x, y + line * (f->h + 2), p, take, c, x + w);
            line++;
            p += take;
            seg -= take;
            while (seg > 0 && *p == ' ') p++, seg--;
        }
        if (nl) p = nl + 1;
        else break;
    }
}

/* ---- confirm / message ---- */
static bool d_is_message;

static void confirm_render(void)
{
    ui_title(d_title);
    int x = 30, y = CT_Y + 30, w = CP_LCD_W - 60, h = CT_H - 60;
    draw_panel(x, y, w, h);
    gfx_icon(d_is_message ? ICON_INFO : ICON_WARN, x + 14, y + 14, d_danger ? C_BAD : C_WARN);
    gfx_text(&CP_FONT_BODY, x + 40, y + 12, d_title, C_TEXT);
    wrap_text(d_msg, x + 14, y + 46, w - 28, &CP_FONT_BODY, C_TEXT);
    if (d_is_message) {
        ui_hints("OK Continue");
    } else {
        gfx_text(&CP_FONT_BODY, x + 14, y + h - 30, "[Y] Yes    [N] No", d_danger ? C_BAD : C_ACCENT);
        ui_hints("Y / OK = Yes    N / ESC = No");
    }
}

static bool confirm_key(const cp_key_t *k)
{
    if (d_is_message) {
        if (k->code == K_OK || k->code == K_ENTER || k->code == K_ESC) d_return(1);
        return true;
    }
    if ((k->code == K_CHAR && (k->ch == 'y' || k->ch == 'Y')) || k->code == K_OK || k->code == K_ENTER) d_return(1);
    else if ((k->code == K_CHAR && (k->ch == 'n' || k->ch == 'N')) || k->code == K_ESC) d_return(0);
    return true;
}

static screen_t SCR_CONFIRM = {.name = "confirm", .key = confirm_key, .render = confirm_render};

void dlg_confirm(int id, const char *title, const char *msg, bool danger)
{
    d_id = id;
    d_owner = ui_top();
    d_danger = danger;
    d_is_message = false;
    snprintf(d_title, sizeof(d_title), "%s", title);
    snprintf(d_msg, sizeof(d_msg), "%s", msg);
    ui_push(&SCR_CONFIRM);
}

void dlg_message(const char *title, const char *msg)
{
    d_id = -1;
    d_owner = NULL;
    d_danger = false;
    d_is_message = true;
    snprintf(d_title, sizeof(d_title), "%s", title);
    snprintf(d_msg, sizeof(d_msg), "%s", msg);
    ui_push(&SCR_CONFIRM);
}

/* ---- prompt ---- */
static tf_t p_tf;
static char p_label[96];

static void prompt_render(void)
{
    ui_title(d_title);
    int x = 20, y = CT_Y + 40, w = CP_LCD_W - 40;
    draw_panel(x, y, w, 150);
    gfx_text(&CP_FONT_BODY, x + 14, y + 12, d_title, C_TEXT);
    wrap_text(p_label, x + 14, y + 40, w - 28, &CP_FONT_SMALL, C_DIM);
    tf_draw(&p_tf, x + 14, y + 84, w - 28, 34, true, &CP_FONT_BODY);
    ui_hints(p_tf.masked ? "OK Accept  ESC Cancel  MENU Show/hide  SYM Symbols" : "OK Accept  ESC Cancel  SYM Symbols");
}

static void prompt_result(int id, int value)
{
    (void)id;
    if (value > 0) tf_insert(&p_tf, (uint32_t)value);
}

static bool prompt_key(const cp_key_t *k)
{
    if (k->code == K_OK || k->code == K_ENTER) {
        d_return(1);
        return true;
    }
    if (k->code == K_ESC) {
        tf_clear(&p_tf);
        d_return(0);
        return true;
    }
    if (k->code == K_MENU && p_tf.masked) {
        p_tf.reveal = !p_tf.reveal;
        return true;
    }
    if (k->code == K_SYM) {
        dlg_symbols(0);
        return true;
    }
    return tf_key(&p_tf, k);
}

static screen_t SCR_PROMPT = {
    .name = "prompt", .key = prompt_key, .render = prompt_render, .result = prompt_result, .secret = true};

void dlg_prompt(int id, const char *title, const char *label, bool masked, uint16_t max, const char *initial)
{
    tf_free(&p_tf);
    if (!tf_init(&p_tf, max ? max : 128, masked)) {
        ui_error(CP_ERR_NOMEM);
        return;
    }
    if (initial) tf_set(&p_tf, initial, strlen(initial));
    d_id = id;
    d_owner = ui_top();
    snprintf(d_title, sizeof(d_title), "%s", title);
    snprintf(p_label, sizeof(p_label), "%s", label ? label : "");
    ui_push(&SCR_PROMPT);
}

const char *dlg_prompt_text(size_t *len)
{
    if (len) *len = p_tf.len;
    return p_tf.buf ? p_tf.buf : "";
}

void dlg_prompt_wipe(void)
{
    tf_free(&p_tf);
}

/* ---- choose ---- */
static const char *const *c_items;
static lst_t c_lst;

static void choose_row(int i, int x, int y, int w, int h, bool sel)
{
    (void)w;
    gfx_text(&CP_FONT_BODY, x + 12, y + (h - 20) / 2, c_items[i], sel ? C_WHITE : C_TEXT);
}

static void choose_render(void)
{
    ui_title(d_title);
    int h = CP_MIN(c_lst.count, 7) * ROW_H + 44;
    int x = 60, y = CT_Y + (CT_H - h) / 2, w = CP_LCD_W - 120;
    draw_panel(x, y, w, h);
    gfx_text(&CP_FONT_BODY, x + 12, y + 10, d_title, C_ACCENT);
    lst_draw(&c_lst, x + 2, y + 40, w - 4, h - 42, ROW_H, choose_row);
    ui_hints("OK Select  ESC Cancel");
}

static bool choose_key(const cp_key_t *k)
{
    if (lst_key(&c_lst, k)) return true;
    if (k->code == K_OK || k->code == K_ENTER) d_return(c_lst.sel);
    else if (k->code == K_ESC) d_return(-1);
    return true;
}

static screen_t SCR_CHOOSE = {.name = "choose", .key = choose_key, .render = choose_render};

void dlg_choose(int id, const char *title, const char *const *items, int n, int sel)
{
    d_id = id;
    d_owner = ui_top();
    snprintf(d_title, sizeof(d_title), "%s", title);
    c_items = items;
    memset(&c_lst, 0, sizeof(c_lst));
    c_lst.count = n;
    c_lst.sel = sel;
    c_lst.rows = 7;
    ui_push(&SCR_CHOOSE);
}

/* ---- symbol picker ---- */
static const uint16_t SYMS[] = {
    '!', '"', '#', '$', '%', '&', '\'', '(', ')', '*', '+', ',', '-', '.', '/', ':', ';', '<', '=', '>', '?', '@',
    '[', '\\', ']', '^', '_', '`', '{', '|', '}', '~', 0xA3, 0xA5, 0xA2, 0xA7, 0xB0, 0xB1,
    0xB5, 0xBF, 0xA1, 0xC4, 0xC5, 0xC6, 0xC7, 0xC9, 0xD1, 0xD6, 0xD8, 0xDC, 0xDF, 0xE0, 0xE1, 0xE2, 0xE4, 0xE5,
    0xE6, 0xE7, 0xE8, 0xE9, 0xEA, 0xEB, 0xED, 0xEE, 0xEF, 0xF1, 0xF3, 0xF4, 0xF6, 0xF8, 0xFA, 0xFC, 0xFF};
#define SYM_COLS 12
static int s_sel;

static void sym_render(void)
{
    ui_title("Symbols");
    int n = (int)CP_ARRAY_LEN(SYMS);
    int x0 = 24, y0 = CT_Y + 16;
    for (int i = 0; i < n; i++) {
        int cx = x0 + (i % SYM_COLS) * 36, cy = y0 + (i / SYM_COLS) * 40;
        if (i == s_sel) gfx_fill(cx - 4, cy - 4, 34, 36, C_SEL);
        gfx_glyph(&CP_FONT_LARGE, cx + 6, cy, SYMS[i], C_TEXT);
    }
    ui_hints("Arrows move  OK Insert  ESC Close");
}

static bool sym_key(const cp_key_t *k)
{
    int n = (int)CP_ARRAY_LEN(SYMS);
    switch (k->code) {
    case K_LEFT: s_sel = (s_sel + n - 1) % n; break;
    case K_RIGHT: s_sel = (s_sel + 1) % n; break;
    case K_UP: s_sel = (s_sel - SYM_COLS + n) % n; break;
    case K_DOWN: s_sel = (s_sel + SYM_COLS) % n; break;
    case K_OK:
    case K_ENTER: d_return(SYMS[s_sel]); break;
    case K_ESC:
    case K_SYM: d_return(0); break;
    default: break;
    }
    return true;
}

static screen_t SCR_SYMS = {.name = "symbols", .key = sym_key, .render = sym_render};

void dlg_symbols(int id)
{
    d_id = id;
    d_owner = ui_top();
    ui_push(&SCR_SYMS);
}

/* ---- group picker ---- */
static uint16_t g_order[CP_MAX_GROUPS];
static uint8_t g_depth[CP_MAX_GROUPS];
static lst_t g_lst;

static int g_walk(int parent, int depth, int n)
{
    uint16_t kids[64];
    int k = cp_db_subgroups(&G.ses.db, parent, kids, 64);
    for (int i = 0; i < k && n < (int)CP_MAX_GROUPS; i++) {
        g_order[n] = kids[i];
        g_depth[n] = (uint8_t)depth;
        n++;
        n = g_walk(kids[i], depth + 1, n);
    }
    return n;
}

static void group_row(int i, int x, int y, int w, int h, bool sel)
{
    (void)w;
    int gx = x + 10 + g_depth[i] * 18;
    gfx_icon(ICON_FOLDER, gx, y + (h - 16) / 2, sel ? C_WHITE : C_WARN);
    gfx_text(&CP_FONT_BODY, gx + 22, y + (h - 20) / 2, G.ses.db.groups[g_order[i]].name, sel ? C_WHITE : C_TEXT);
}

static void group_render(void)
{
    ui_title("Choose group");
    lst_draw(&g_lst, 0, CT_Y + 4, CP_LCD_W, CT_H - 8, ROW_H, group_row);
    ui_hints("OK Select  ESC Cancel");
}

static bool group_key(const cp_key_t *k)
{
    if (lst_key(&g_lst, k)) return true;
    if (k->code == K_OK || k->code == K_ENTER) d_return(g_order[g_lst.sel]);
    else if (k->code == K_ESC) d_return(-1);
    return true;
}

static screen_t SCR_GROUPPICK = {.name = "group-picker", .key = group_key, .render = group_render};

void dlg_group(int id, int current)
{
    d_id = id;
    d_owner = ui_top();
    g_order[0] = 0;
    g_depth[0] = 0;
    int n = g_walk(0, 1, 1);
    memset(&g_lst, 0, sizeof(g_lst));
    g_lst.count = n;
    for (int i = 0; i < n; i++)
        if (g_order[i] == current) g_lst.sel = i;
    ui_push(&SCR_GROUPPICK);
}
