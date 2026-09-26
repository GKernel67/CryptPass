/*
 * Streaming gzip (RFC 1952) wrapper around miniz tinfl/tdefl.
 * On ESP32-S3 the ROM copy of miniz is used; on the host the vendored copy.
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include "cp/cp.h"

typedef int (*cp_sink_fn)(void *ctx, const uint8_t *buf, size_t n);

typedef struct cp_gunzip cp_gunzip_t;
cp_gunzip_t *cp_gunzip_new(cp_sink_fn sink, void *ctx);
int cp_gunzip_feed(cp_gunzip_t *g, const uint8_t *in, size_t n);
int cp_gunzip_finish(cp_gunzip_t *g); /* validates CRC-32 and ISIZE */
void cp_gunzip_free(cp_gunzip_t *g);

typedef struct cp_gzip cp_gzip_t;
cp_gzip_t *cp_gzip_new(cp_sink_fn sink, void *ctx);
int cp_gzip_feed(cp_gzip_t *g, const uint8_t *in, size_t n);
int cp_gzip_finish(cp_gzip_t *g);
void cp_gzip_free(cp_gzip_t *g);
