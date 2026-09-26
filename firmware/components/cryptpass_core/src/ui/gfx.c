/*
 * SPDX-License-Identifier: Apache-2.0
 */
#include "gfx.h"

#include <string.h>

#include "cp/platform.h"

#define W CP_LCD_W
#define H CP_LCD_H
#define BAND 16
#define NBANDS (H / BAND)

static uint16_t *fb;
static uint32_t band_hash[NBANDS];
static bool force_all = true;

void gfx_begin(void)
{
    fb = cp_plat_framebuffer();
}

static uint32_t hash_band(int b)
{
    const uint32_t *p = (const uint32_t *)(fb + b * BAND * W);
    uint32_t h = 2166136261u;
    for (int i = 0; i < BAND * W / 2; i++) h = (h ^ p[i]) * 16777619u;
    return h;
}

void gfx_end(void)
{
    int run_start = -1;
    for (int b = 0; b <= NBANDS; b++) {
        bool changed = false;
        if (b < NBANDS) {
            uint32_t h = hash_band(b);
            changed = force_all || h != band_hash[b];
            band_hash[b] = h;
        }
        if (changed && run_start < 0) run_start = b;
        if (!changed && run_start >= 0) {
            cp_plat_display_flush(0, run_start * BAND, W, (b - run_start) * BAND);
            run_start = -1;
        }
    }
    force_all = false;
}

void gfx_force_full(void);
void gfx_force_full(void)
{
    force_all = true;
}

void gfx_clear(uint16_t c)
{
    for (int i = 0; i < W * H; i++) fb[i] = c;
}

void gfx_fill(int x, int y, int w, int h, uint16_t c)
{
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > W) w = W - x;
    if (y + h > H) h = H - y;
    if (w <= 0 || h <= 0) return;
    for (int j = 0; j < h; j++) {
        uint16_t *p = fb + (y + j) * W + x;
        for (int i = 0; i < w; i++) p[i] = c;
    }
}

void gfx_hline(int x, int y, int w, uint16_t c)
{
    gfx_fill(x, y, w, 1, c);
}

void gfx_rect(int x, int y, int w, int h, uint16_t c)
{
    gfx_fill(x, y, w, 1, c);
    gfx_fill(x, y + h - 1, w, 1, c);
    gfx_fill(x, y, 1, h, c);
    gfx_fill(x + w - 1, y, 1, h, c);
}

static inline uint16_t blend(uint16_t bg, uint16_t fg, uint8_t a /*0..15*/)
{
    if (a == 0) return bg;
    if (a == 15) return fg;
    uint32_t rb = ((fg & 0xF81F) * a + (bg & 0xF81F) * (15 - a)) / 15;
    uint32_t g = ((fg & 0x07E0) * a + (bg & 0x07E0) * (15 - a)) / 15;
    return (uint16_t)((rb & 0xF81F) | (g & 0x07E0));
}

/* ------------------------------------------------------------------ UTF-8 */

uint32_t utf8_next(const char **s, const char *end)
{
    const unsigned char *p = (const unsigned char *)*s;
    if ((const char *)p >= end) return 0;
    uint32_t c = p[0];
    int n = 0;
    if (c < 0x80) n = 0;
    else if ((c & 0xE0) == 0xC0) { c &= 0x1F; n = 1; }
    else if ((c & 0xF0) == 0xE0) { c &= 0x0F; n = 2; }
    else if ((c & 0xF8) == 0xF0) { c &= 0x07; n = 3; }
    else { *s += 1; return 0xFFFD; }
    if ((const char *)p + n >= end) { *s = end; return 0xFFFD; } /* truncated sequence */
    for (int i = 1; i <= n; i++) {
        if ((p[i] & 0xC0) != 0x80) { *s += i; return 0xFFFD; }
        c = (c << 6) | (p[i] & 0x3F);
    }
    *s += n + 1;
    return c;
}

size_t utf8_prev_len(const char *s, size_t pos)
{
    if (pos == 0) return 0;
    size_t i = pos - 1, n = 1;
    while (i > 0 && n < 4 && (((unsigned char)s[i]) & 0xC0) == 0x80) {
        i--;
        n++;
    }
    return n;
}

size_t utf8_encode(uint32_t cp, char out[4])
{
    if (cp < 0x80) { out[0] = (char)cp; return 1; }
    if (cp < 0x800) { out[0] = (char)(0xC0 | (cp >> 6)); out[1] = (char)(0x80 | (cp & 0x3F)); return 2; }
    if (cp < 0x10000) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | (cp >> 18));
    out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

size_t utf8_count(const char *s, size_t n)
{
    size_t c = 0;
    const char *e = s + n;
    while (s < e) {
        utf8_next(&s, e);
        c++;
    }
    return c;
}

/* ------------------------------------------------------------------- text */

static const uint8_t *glyph_of(const cp_font_t *f, uint32_t cp)
{
    int lo = 0, hi = f->count - 1;
    while (lo <= hi) {
        int m = (lo + hi) / 2;
        if (f->codepoints[m] == cp) return f->glyphs + (size_t)m * f->stride;
        if (f->codepoints[m] < cp) lo = m + 1;
        else hi = m - 1;
    }
    return NULL;
}

int gfx_glyph(const cp_font_t *f, int x, int y, uint32_t cp, uint16_t fg)
{
    const uint8_t *g = glyph_of(f, cp);
    if (!g) g = glyph_of(f, '?');
    if (!g) return f->w;
    for (int j = 0; j < f->h; j++) {
        int yy = y + j;
        if (yy < 0 || yy >= H) continue;
        for (int i = 0; i < f->w; i++) {
            int xx = x + i;
            if (xx < 0 || xx >= W) continue;
            int k = j * f->w + i;
            uint8_t a = (k & 1) ? (g[k >> 1] & 0x0F) : (g[k >> 1] >> 4);
            if (a) fb[yy * W + xx] = blend(fb[yy * W + xx], fg, a);
        }
    }
    return f->w;
}

int gfx_text_n(const cp_font_t *f, int x, int y, const char *s, size_t n, uint16_t fg, int x_max)
{
    const char *p = s, *e = s + n;
    int x0 = x;
    if (x_max <= 0) x_max = W;
    while (p < e && *p) {
        const char *save = p;
        uint32_t cp = utf8_next(&p, e);
        if (cp == '\n' || cp == '\r' || cp == '\t') cp = ' ';
        if (x + f->w > x_max) {
            /* not enough room: replace last visible char with an ellipsis */
            (void)save;
            if (x - f->w >= x0) {
                gfx_fill(x - f->w, y, f->w, f->h, fb[y * W + (x - f->w)] /*approx bg*/);
                gfx_glyph(f, x - f->w, y, 0x2026, fg);
            }
            return x - x0;
        }
        x += gfx_glyph(f, x, y, cp, fg);
    }
    return x - x0;
}

int gfx_text(const cp_font_t *f, int x, int y, const char *s, uint16_t fg)
{
    return gfx_text_n(f, x, y, s ? s : "", s ? strlen(s) : 0, fg, W);
}

int gfx_text_clip(const cp_font_t *f, int x, int y, const char *s, uint16_t fg, int x_max)
{
    return gfx_text_n(f, x, y, s ? s : "", s ? strlen(s) : 0, fg, x_max);
}

int gfx_text_width(const cp_font_t *f, const char *s)
{
    return (int)utf8_count(s ? s : "", s ? strlen(s) : 0) * f->w;
}

void gfx_text_center(const cp_font_t *f, int y, const char *s, uint16_t fg)
{
    int w = gfx_text_width(f, s);
    gfx_text(f, (W - w) / 2, y, s, fg);
}

/* ------------------------------------------------------------------ icons */

/* 16x16 1-bpp icons, one uint16 per row, MSB = left pixel. */
static const uint16_t ICONS[][16] = {
    [ICON_LOCK] = {0x0000, 0x07E0, 0x0FF0, 0x1C38, 0x1818, 0x1818, 0x1818, 0x7FFE, 0x7FFE, 0x7E7E, 0x7C3E, 0x7E7E,
                   0x7E7E, 0x7FFE, 0x7FFE, 0x0000},
    [ICON_UNLOCK] = {0x0000, 0x07E0, 0x0FF0, 0x1C38, 0x1818, 0x1800, 0x1800, 0x7FFE, 0x7FFE, 0x7E7E, 0x7C3E, 0x7E7E,
                     0x7E7E, 0x7FFE, 0x7FFE, 0x0000},
    [ICON_FOLDER] = {0x0000, 0x0000, 0x7C00, 0x7E00, 0xFFFE, 0xFFFE, 0xC006, 0xC006, 0xC006, 0xC006, 0xC006, 0xC006,
                     0xC006, 0xFFFE, 0xFFFE, 0x0000},
    [ICON_KEY] = {0x0000, 0x0000, 0x1C00, 0x3E00, 0x6300, 0x6300, 0x63FE, 0x63FE, 0x3E36, 0x1C36, 0x0000, 0x0000,
                  0x0000, 0x0000, 0x0000, 0x0000},
    [ICON_STAR] = {0x0000, 0x0180, 0x0180, 0x03C0, 0x03C0, 0xFFFF, 0x7FFE, 0x3FFC, 0x1FF8, 0x0FF0, 0x1FF8, 0x1E78,
                   0x3C3C, 0x3818, 0x2004, 0x0000},
    [ICON_USB] = {0x0180, 0x03C0, 0x07E0, 0x0180, 0x0198, 0x19BC, 0x3DBC, 0x3D98, 0x1998, 0x0DB0, 0x07E0, 0x0180,
                  0x0180, 0x03C0, 0x03C0, 0x0000},
    [ICON_BOLT] = {0x0000, 0x00F0, 0x01E0, 0x03C0, 0x0780, 0x0F00, 0x1FF8, 0x3FF0, 0x00E0, 0x01C0, 0x0380, 0x0700,
                   0x0E00, 0x0C00, 0x0800, 0x0000},
    [ICON_WARN] = {0x0000, 0x0180, 0x03C0, 0x03C0, 0x0660, 0x0660, 0x0DB0, 0x0DB0, 0x1998, 0x1998, 0x3FFC, 0x318C,
                   0x7FFE, 0x7FFE, 0x0000, 0x0000},
    [ICON_SEARCH] = {0x0000, 0x0F80, 0x1FC0, 0x38E0, 0x3060, 0x3060, 0x3060, 0x38E0, 0x1FF0, 0x0FB8, 0x001C, 0x000E,
                     0x0007, 0x0003, 0x0000, 0x0000},
    [ICON_GEAR] = {0x0000, 0x0180, 0x1998, 0x1FF8, 0x0FF0, 0x1C38, 0x7818, 0x7818, 0x7818, 0x1C38, 0x0FF0, 0x1FF8,
                   0x1998, 0x0180, 0x0000, 0x0000},
    [ICON_DB] = {0x0000, 0x0FF0, 0x3FFC, 0x700E, 0x3FFC, 0x4FF2, 0x700E, 0x3FFC, 0x4FF2, 0x700E, 0x3FFC, 0x4FF2,
                 0x700E, 0x3FFC, 0x0FF0, 0x0000},
    [ICON_INFO] = {0x0000, 0x07E0, 0x1FF8, 0x3E7C, 0x3E7C, 0x7FFE, 0x7C7E, 0x7E7E, 0x7E7E, 0x7E7E, 0x3E7C, 0x3C3C,
                   0x1FF8, 0x07E0, 0x0000, 0x0000},
    [ICON_DICE] = {0x0000, 0x7FFE, 0x4002, 0x4C32, 0x4C32, 0x4002, 0x4002, 0x4182, 0x4182, 0x4002, 0x4002, 0x4C32,
                   0x4C32, 0x4002, 0x7FFE, 0x0000},
    [ICON_BATT] = {0x0000, 0x0000, 0x0000, 0x0000, 0xFFF8, 0x8008, 0x800E, 0x800E, 0x800E, 0x800E, 0x8008, 0xFFF8,
                   0x0000, 0x0000, 0x0000, 0x0000},
    [ICON_LIST] = {0x0000, 0x0000, 0x6FFE, 0x6FFE, 0x0000, 0x0000, 0x6FFE, 0x6FFE, 0x0000, 0x0000, 0x6FFE, 0x6FFE,
                   0x0000, 0x0000, 0x0000, 0x0000},
    [ICON_CHECK] = {0x0000, 0x0000, 0x0003, 0x0007, 0x000E, 0x001C, 0x0038, 0xC070, 0xE0E0, 0x71C0, 0x3B80, 0x1F00,
                    0x0E00, 0x0400, 0x0000, 0x0000},
    [ICON_BACK] = {0x0000, 0x0000, 0x0300, 0x0600, 0x0C00, 0x1800, 0x3FFC, 0x3FFC, 0x1800, 0x0C00, 0x0600, 0x0300,
                   0x0000, 0x0000, 0x0000, 0x0000},
};

void gfx_icon(int icon, int x, int y, uint16_t c)
{
    if (icon < 0 || icon >= (int)CP_ARRAY_LEN(ICONS)) return;
    for (int j = 0; j < 16; j++) {
        uint16_t row = ICONS[icon][j];
        for (int i = 0; i < 16; i++)
            if (row & (0x8000u >> i)) gfx_fill(x + i, y + j, 1, 1, c);
    }
}

void gfx_battery(int x, int y, int pct, bool charging)
{
    uint16_t c = pct <= 5 ? C_BAD : pct <= 15 ? C_WARN : C_TEXT;
    gfx_rect(x, y + 3, 22, 11, c);
    gfx_fill(x + 22, y + 6, 2, 5, c);
    int w = (pct < 0 ? 0 : pct > 100 ? 100 : pct) * 18 / 100;
    gfx_fill(x + 2, y + 5, w, 7, charging ? C_OK : c);
    if (charging) gfx_icon(ICON_BOLT, x + 26, y, C_OK);
}
