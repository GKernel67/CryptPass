/*
 * Minimal RGB565 renderer for the 480x320 frame buffer.
 * Secret text is drawn directly from caller buffers into pixels; the renderer
 * keeps no copies of strings.
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include "cp/cp.h"

typedef struct {
    uint8_t w, h;           /* cell size */
    uint16_t stride;        /* bytes per glyph (4 bpp) */
    uint16_t count;
    const uint16_t *codepoints; /* sorted */
    const uint8_t *glyphs;
} cp_font_t;

extern const cp_font_t CP_FONT_SMALL; /* 8x16 */
extern const cp_font_t CP_FONT_BODY;  /* 10x20 */
extern const cp_font_t CP_FONT_LARGE; /* 14x28 */

#define RGB(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))

/* Theme */
#define C_BG RGB(0x10, 0x14, 0x18)
#define C_PANEL RGB(0x1B, 0x22, 0x29)
#define C_LINE RGB(0x30, 0x36, 0x3D)
#define C_TEXT RGB(0xE6, 0xED, 0xF3)
#define C_DIM RGB(0x8B, 0x94, 0x9E)
#define C_ACCENT RGB(0x2F, 0x81, 0xF7)
#define C_SEL RGB(0x1F, 0x4F, 0x9B)
#define C_OK RGB(0x3F, 0xB9, 0x50)
#define C_WARN RGB(0xD2, 0x99, 0x22)
#define C_BAD RGB(0xF8, 0x51, 0x49)
#define C_WHITE RGB(0xFF, 0xFF, 0xFF)
#define C_BLACK RGB(0, 0, 0)

void gfx_begin(void); /* start a frame */
void gfx_end(void);   /* flush changed regions */
void gfx_clear(uint16_t c);
void gfx_fill(int x, int y, int w, int h, uint16_t c);
void gfx_rect(int x, int y, int w, int h, uint16_t c);
void gfx_hline(int x, int y, int w, uint16_t c);
/* UTF-8 text; returns advance width. Clips at x_max (exclusive) with an ellipsis if cut. */
int gfx_text(const cp_font_t *f, int x, int y, const char *s, uint16_t fg);
int gfx_text_n(const cp_font_t *f, int x, int y, const char *s, size_t n, uint16_t fg, int x_max);
int gfx_text_clip(const cp_font_t *f, int x, int y, const char *s, uint16_t fg, int x_max);
int gfx_text_width(const cp_font_t *f, const char *s);
int gfx_glyph(const cp_font_t *f, int x, int y, uint32_t cp, uint16_t fg);
void gfx_text_center(const cp_font_t *f, int y, const char *s, uint16_t fg);

/* Icons (16x16) */
enum { ICON_LOCK, ICON_UNLOCK, ICON_FOLDER, ICON_KEY, ICON_STAR, ICON_USB, ICON_BOLT, ICON_WARN, ICON_SEARCH,
       ICON_GEAR, ICON_DB, ICON_INFO, ICON_DICE, ICON_BATT, ICON_LIST, ICON_CHECK, ICON_BACK };
void gfx_icon(int icon, int x, int y, uint16_t c);
void gfx_battery(int x, int y, int pct, bool charging);

/* UTF-8 helpers */
uint32_t utf8_next(const char **s, const char *end);
size_t utf8_prev_len(const char *s, size_t pos); /* bytes of the code point ending at pos */
size_t utf8_encode(uint32_t cp, char out[4]);
size_t utf8_count(const char *s, size_t n);
