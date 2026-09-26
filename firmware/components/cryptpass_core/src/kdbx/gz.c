/*
 * SPDX-License-Identifier: Apache-2.0
 */
#include "gz.h"

#include <string.h>

#include "cp/platform.h"
#include "cp/secmem.h"
#include "miniz.h" /* ESP-IDF: esp_rom/include/miniz.h (ROM); host: vendored miniz */

/* ---------------------------------------------------------------- gunzip */

enum { GZ_HDR, GZ_EXTRA_LEN, GZ_EXTRA, GZ_NAME, GZ_COMMENT, GZ_HCRC, GZ_DEFLATE, GZ_TRAILER, GZ_DONE };

struct cp_gunzip {
    tinfl_decompressor inf;
    uint8_t dict[TINFL_LZ_DICT_SIZE];
    size_t dict_ofs;
    int state;
    uint8_t hdr[10];
    size_t have;
    uint8_t flags;
    uint32_t skip;
    uint8_t trailer[8];
    uint32_t crc;
    uint32_t isize;
    cp_sink_fn sink;
    void *ctx;
};

cp_gunzip_t *cp_gunzip_new(cp_sink_fn sink, void *ctx)
{
    cp_gunzip_t *g = (cp_gunzip_t *)cp_plat_alloc_large(sizeof(*g));
    if (!g) return NULL;
    memset(g, 0, sizeof(*g));
    tinfl_init(&g->inf);
    g->sink = sink;
    g->ctx = ctx;
    g->crc = (uint32_t)mz_crc32(0, NULL, 0);
    return g;
}

/* Upper bound on decompressed XML (4,000 entries x 64 KiB fields could not
 * be stored anyway); stops decompression bombs from keeping the device busy. */
#define GZ_MAX_OUTPUT (64u * 1024u * 1024u)

static int gz_emit(cp_gunzip_t *g, const uint8_t *p, size_t n)
{
    if (g->isize + n > GZ_MAX_OUTPUT) return CP_ERR_LIMIT;
    g->crc = (uint32_t)mz_crc32(g->crc, p, n);
    g->isize += (uint32_t)n;
    return g->sink(g->ctx, p, n);
}

int cp_gunzip_feed(cp_gunzip_t *g, const uint8_t *in, size_t n)
{
    size_t i = 0;
    while (i < n) {
        switch (g->state) {
        case GZ_HDR:
            g->hdr[g->have++] = in[i++];
            if (g->have == 10) {
                if (g->hdr[0] != 0x1f || g->hdr[1] != 0x8b || g->hdr[2] != 8) return CP_ERR_FORMAT;
                g->flags = g->hdr[3];
                if (g->flags & 0xE0) return CP_ERR_FORMAT;
                g->have = 0;
                g->state = (g->flags & 4) ? GZ_EXTRA_LEN : (g->flags & 8) ? GZ_NAME : (g->flags & 16) ? GZ_COMMENT
                                                                    : (g->flags & 2)  ? GZ_HCRC
                                                                                      : GZ_DEFLATE;
            }
            break;
        case GZ_EXTRA_LEN:
            g->skip |= (uint32_t)in[i++] << (8 * g->have);
            if (++g->have == 2) {
                g->have = 0;
                g->state = g->skip ? GZ_EXTRA : ((g->flags & 8) ? GZ_NAME : (g->flags & 16) ? GZ_COMMENT
                                                                         : (g->flags & 2)  ? GZ_HCRC
                                                                                           : GZ_DEFLATE);
            }
            break;
        case GZ_EXTRA: {
            size_t take = CP_MIN((size_t)g->skip, n - i);
            i += take;
            g->skip -= (uint32_t)take;
            if (!g->skip)
                g->state = (g->flags & 8) ? GZ_NAME : (g->flags & 16) ? GZ_COMMENT : (g->flags & 2) ? GZ_HCRC : GZ_DEFLATE;
            break;
        }
        case GZ_NAME:
            if (in[i++] == 0) g->state = (g->flags & 16) ? GZ_COMMENT : (g->flags & 2) ? GZ_HCRC : GZ_DEFLATE;
            break;
        case GZ_COMMENT:
            if (in[i++] == 0) g->state = (g->flags & 2) ? GZ_HCRC : GZ_DEFLATE;
            break;
        case GZ_HCRC:
            i++;
            if (++g->have == 2) {
                g->have = 0;
                g->state = GZ_DEFLATE;
            }
            break;
        case GZ_DEFLATE: {
            size_t in_bytes = n - i;
            size_t out_bytes = TINFL_LZ_DICT_SIZE - g->dict_ofs;
            tinfl_status st = tinfl_decompress(&g->inf, in + i, &in_bytes, g->dict, g->dict + g->dict_ofs, &out_bytes,
                                               TINFL_FLAG_HAS_MORE_INPUT);
            i += in_bytes;
            if (out_bytes) {
                CP_TRY(gz_emit(g, g->dict + g->dict_ofs, out_bytes));
                g->dict_ofs = (g->dict_ofs + out_bytes) & (TINFL_LZ_DICT_SIZE - 1);
            }
            if (st == TINFL_STATUS_DONE) {
                g->state = GZ_TRAILER;
                g->have = 0;
            } else if (st < 0) {
                return CP_ERR_FORMAT;
            } else if (st == TINFL_STATUS_NEEDS_MORE_INPUT && i >= n) {
                return CP_OK;
            }
            break;
        }
        case GZ_TRAILER:
            g->trailer[g->have++] = in[i++];
            if (g->have == 8) g->state = GZ_DONE;
            break;
        case GZ_DONE:
        default:
            /* Trailing bytes after the gzip member are not allowed in KDBX. */
            return CP_ERR_FORMAT;
        }
    }
    return CP_OK;
}

int cp_gunzip_finish(cp_gunzip_t *g)
{
    if (g->state != GZ_DONE) return CP_ERR_FORMAT;
    if (cp_rd32(g->trailer) != g->crc || cp_rd32(g->trailer + 4) != g->isize) return CP_ERR_INTEGRITY;
    return CP_OK;
}

void cp_gunzip_free(cp_gunzip_t *g)
{
    cp_large_free_wipe(g, sizeof(*g));
}

/* ------------------------------------------------------------------ gzip */

#define GZ_OUT 4096

struct cp_gzip {
    tdefl_compressor def;
    uint8_t out[GZ_OUT];
    uint32_t crc;
    uint32_t isize;
    cp_sink_fn sink;
    void *ctx;
};

cp_gzip_t *cp_gzip_new(cp_sink_fn sink, void *ctx)
{
    cp_gzip_t *g = (cp_gzip_t *)cp_plat_alloc_large(sizeof(*g));
    if (!g) return NULL;
    memset(g, 0, sizeof(*g));
    g->sink = sink;
    g->ctx = ctx;
    g->crc = (uint32_t)mz_crc32(0, NULL, 0);
    /* Raw deflate (no zlib header), 128 probes ~ level 6. */
    if (tdefl_init(&g->def, NULL, NULL, TDEFL_DEFAULT_MAX_PROBES) != TDEFL_STATUS_OKAY) {
        cp_large_free_wipe(g, sizeof(*g));
        return NULL;
    }
    static const uint8_t hdr[10] = {0x1f, 0x8b, 8, 0, 0, 0, 0, 0, 0, 0xff};
    if (sink(ctx, hdr, sizeof(hdr))) {
        cp_large_free_wipe(g, sizeof(*g));
        return NULL;
    }
    return g;
}

static int gz_run(cp_gzip_t *g, const uint8_t *in, size_t n, tdefl_flush fl)
{
    for (;;) {
        size_t in_bytes = n;
        size_t out_bytes = GZ_OUT;
        tdefl_status st = tdefl_compress(&g->def, in, &in_bytes, g->out, &out_bytes, fl);
        if (st < 0) return CP_ERR_FORMAT;
        in += in_bytes;
        n -= in_bytes;
        if (out_bytes) CP_TRY(g->sink(g->ctx, g->out, out_bytes));
        if (fl == TDEFL_FINISH) {
            if (st == TDEFL_STATUS_DONE) return CP_OK;
        } else if (n == 0 && out_bytes < GZ_OUT) {
            return CP_OK;
        }
    }
}

int cp_gzip_feed(cp_gzip_t *g, const uint8_t *in, size_t n)
{
    if (!n) return CP_OK;
    g->crc = (uint32_t)mz_crc32(g->crc, in, n);
    g->isize += (uint32_t)n;
    return gz_run(g, in, n, TDEFL_NO_FLUSH);
}

int cp_gzip_finish(cp_gzip_t *g)
{
    CP_TRY(gz_run(g, NULL, 0, TDEFL_FINISH));
    uint8_t tr[8];
    cp_wr32(tr, g->crc);
    cp_wr32(tr + 4, g->isize);
    return g->sink(g->ctx, tr, sizeof(tr));
}

void cp_gzip_free(cp_gzip_t *g)
{
    cp_large_free_wipe(g, sizeof(*g));
}
