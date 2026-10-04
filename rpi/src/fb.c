/*
 * Frame buffer through the VideoCore property interface. The GPU scales the
 * 480x320 RGB565 surface to whatever display is attached (HDMI, DSI 7",
 * 3.5"/5" HDMI panels), so the portable UI renders unchanged.
 * The core renders into its own (cached) buffer; flush copies dirty bands.
 * SPDX-License-Identifier: Apache-2.0
 */
#include <string.h>

#include "rpi.h"

static volatile uint16_t *s_fb;
static uint32_t s_pitch, s_w, s_h, s_size;
static bool s_blank;
static uint16_t s_lut_rb[32][101 / 4 + 1], s_lut_g[64][101 / 4 + 1];

bool fb_ready(void)
{
    return s_fb != NULL;
}

bool fb_init(int w, int h)
{
    volatile uint32_t *b = mbox_buffer();
    uint32_t i = 0;
    b[i++] = 0;
    b[i++] = 0;
    b[i++] = 0x00048003; b[i++] = 8; b[i++] = 8; b[i++] = (uint32_t)w; b[i++] = (uint32_t)h; /* physical */
    b[i++] = 0x00048004; b[i++] = 8; b[i++] = 8; b[i++] = (uint32_t)w; b[i++] = (uint32_t)h; /* virtual */
    b[i++] = 0x00048009; b[i++] = 8; b[i++] = 8; b[i++] = 0; b[i++] = 0;                     /* offset */
    b[i++] = 0x00048005; b[i++] = 4; b[i++] = 4; b[i++] = 16;                                /* depth */
    b[i++] = 0x00048006; b[i++] = 4; b[i++] = 4; b[i++] = 1;                                 /* RGB order */
    uint32_t alloc = i;
    b[i++] = 0x00040001; b[i++] = 8; b[i++] = 4; b[i++] = 4096; b[i++] = 0;                  /* allocate */
    uint32_t pitch = i;
    b[i++] = 0x00040008; b[i++] = 4; b[i++] = 0; b[i++] = 0;                                 /* pitch */
    b[i++] = 0;
    b[0] = i * 4u;
    if (!mbox_call(b)) return false;
    uint32_t addr = b[alloc + 3] & 0x3FFFFFFFu;
    s_size = b[alloc + 4];
    s_pitch = b[pitch + 3];
    if (!addr || !s_size || s_pitch < (uint32_t)w * 2u) return false;
    s_w = (uint32_t)w;
    s_h = (uint32_t)h;
    mmu_set_uncached(addr, s_size);
    s_fb = (volatile uint16_t *)(uintptr_t)addr;
    for (uint32_t y = 0; y < s_h; y++)
        for (uint32_t x = 0; x < s_w; x++) s_fb[y * (s_pitch / 2) + x] = 0;
    /* brightness lookup (HDMI panels rarely expose a backlight: dim the pixels instead) */
    for (int p = 0; p <= 25; p++) {
        for (int c = 0; c < 32; c++) s_lut_rb[c][p] = (uint16_t)(c * p * 4 / 100);
        for (int c = 0; c < 64; c++) s_lut_g[c][p] = (uint16_t)(c * p * 4 / 100);
    }
    return true;
}

void fb_flush(const uint16_t *src, int x, int y, int w, int h, uint8_t brightness_pct)
{
    if (!s_fb || s_blank) return;
    if (x < 0 || y < 0 || w <= 0 || h <= 0 || (uint32_t)(x + w) > s_w || (uint32_t)(y + h) > s_h) return;
    int p = brightness_pct >= 100 ? 25 : brightness_pct / 4;
    for (int r = y; r < y + h; r++) {
        const uint16_t *s = src + (size_t)r * s_w + (size_t)x;
        volatile uint16_t *d = s_fb + (size_t)r * (s_pitch / 2u) + (size_t)x;
        if (p == 25) {
            memcpy((void *)d, s, (size_t)w * 2u);
        } else {
            for (int c = 0; c < w; c++) {
                uint16_t v = s[c];
                d[c] = (uint16_t)((s_lut_rb[v >> 11][p] << 11) | (s_lut_g[(v >> 5) & 0x3F][p] << 5) |
                                  s_lut_rb[v & 0x1F][p]);
            }
        }
    }
    dsb();
}

void fb_blank(bool blank)
{
    if (!s_fb) return;
    s_blank = blank;
    if (blank) {
        for (uint32_t r = 0; r < s_h; r++) memset((void *)(s_fb + r * (s_pitch / 2u)), 0, s_w * 2u);
        dsb();
    }
    uint32_t v[1] = {blank ? 1u : 0u};
    mbox_property(MBOX_TAG_BLANK_SCREEN, v, 1, 1); /* also powers HDMI down where supported */
}
