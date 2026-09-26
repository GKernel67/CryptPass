/*
 * SPDX-License-Identifier: Apache-2.0
 */
#include "cp/io.h"

#include <string.h>

#include "cp/platform.h"
#include "cp/secmem.h"

int cp_read_exact(cp_reader_t *r, void *buf, size_t n)
{
    uint8_t *p = (uint8_t *)buf;
    while (n > 0) {
        size_t got = 0;
        CP_TRY(r->read(r->ctx, p, n, &got));
        if (got == 0) return CP_ERR_FORMAT;
        p += got;
        n -= got;
    }
    return CP_OK;
}

static int mem_read(void *ctx, uint8_t *buf, size_t n, size_t *got)
{
    cp_memreader_t *m = (cp_memreader_t *)ctx;
    size_t avail = m->len - m->pos;
    size_t take = CP_MIN(avail, n);
    if (take) memcpy(buf, m->data + m->pos, take);
    m->pos += take;
    *got = take;
    return CP_OK;
}

cp_reader_t cp_memreader(cp_memreader_t *m, const void *data, size_t len)
{
    m->data = (const uint8_t *)data;
    m->len = len;
    m->pos = 0;
    cp_reader_t r = {mem_read, m};
    return r;
}

static int mem_write(void *ctx, const uint8_t *buf, size_t n)
{
    cp_memwriter_t *m = (cp_memwriter_t *)ctx;
    if (n > m->max - m->len) return CP_ERR_LIMIT;
    if (m->len + n > m->cap) {
        size_t ncap = m->cap ? m->cap : 4096;
        while (ncap < m->len + n) ncap *= 2;
        if (ncap > m->max) ncap = m->max;
        uint8_t *nd = (uint8_t *)cp_plat_alloc_large(ncap);
        if (!nd) return CP_ERR_NOMEM;
        if (m->len) memcpy(nd, m->data, m->len);
        cp_large_free_wipe(m->data, m->cap);
        m->data = nd;
        m->cap = ncap;
    }
    memcpy(m->data + m->len, buf, n);
    m->len += n;
    return CP_OK;
}

cp_writer_t cp_memwriter(cp_memwriter_t *m, size_t max)
{
    memset(m, 0, sizeof(*m));
    m->max = max;
    cp_writer_t w = {mem_write, m};
    return w;
}

void cp_memwriter_free(cp_memwriter_t *m)
{
    cp_large_free_wipe(m->data, m->cap);
    memset(m, 0, sizeof(*m));
}

/* ------------------------------------------------------------------ base64 */

static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

size_t cp_b64_enc_len(size_t n)
{
    return ((n + 2) / 3) * 4;
}

size_t cp_b64_encode(const uint8_t *in, size_t n, char *out)
{
    size_t o = 0;
    size_t i = 0;
    for (; i + 2 < n; i += 3) {
        uint32_t v = ((uint32_t)in[i] << 16) | ((uint32_t)in[i + 1] << 8) | in[i + 2];
        out[o++] = B64[(v >> 18) & 63];
        out[o++] = B64[(v >> 12) & 63];
        out[o++] = B64[(v >> 6) & 63];
        out[o++] = B64[v & 63];
    }
    if (i < n) {
        uint32_t v = (uint32_t)in[i] << 16;
        if (i + 1 < n) v |= (uint32_t)in[i + 1] << 8;
        out[o++] = B64[(v >> 18) & 63];
        out[o++] = B64[(v >> 12) & 63];
        out[o++] = (i + 1 < n) ? B64[(v >> 6) & 63] : '=';
        out[o++] = '=';
    }
    out[o] = 0;
    return o;
}

static int b64val(char c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

int cp_b64_decode(const char *in, size_t n, uint8_t *out, size_t out_cap, size_t *out_len)
{
    uint32_t acc = 0;
    int bits = 0;
    size_t o = 0;
    size_t pad = 0;
    size_t sym = 0;
    for (size_t i = 0; i < n; i++) {
        char c = in[i];
        if (c == ' ' || c == '\n' || c == '\r' || c == '\t') continue;
        if (c == '=') {
            pad++;
            continue;
        }
        if (pad) return CP_ERR_FORMAT; /* data after padding */
        int v = b64val(c);
        if (v < 0) return CP_ERR_FORMAT;
        sym++;
        acc = (acc << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (o >= out_cap) return CP_ERR_LIMIT;
            out[o++] = (uint8_t)(acc >> bits);
        }
    }
    if (pad > 2 || (sym % 4) == 1) return CP_ERR_FORMAT;
    acc = 0;
    *out_len = o;
    return CP_OK;
}
