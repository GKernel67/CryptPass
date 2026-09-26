/*
 * Minimal streaming I/O interfaces.
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include "cp/cp.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct cp_reader {
    /* Read up to n bytes; *got < n only at end of stream. */
    int (*read)(void *ctx, uint8_t *buf, size_t n, size_t *got);
    void *ctx;
} cp_reader_t;

typedef struct cp_writer {
    int (*write)(void *ctx, const uint8_t *buf, size_t n);
    void *ctx;
} cp_writer_t;

/* Read exactly n bytes or fail with CP_ERR_FORMAT (truncated). */
int cp_read_exact(cp_reader_t *r, void *buf, size_t n);

/* In-memory reader. */
typedef struct {
    const uint8_t *data;
    size_t len;
    size_t pos;
} cp_memreader_t;
cp_reader_t cp_memreader(cp_memreader_t *m, const void *data, size_t len);

/* Growable in-memory writer (large allocations; wiped on free). */
typedef struct {
    uint8_t *data;
    size_t len;
    size_t cap;
    size_t max;
} cp_memwriter_t;
cp_writer_t cp_memwriter(cp_memwriter_t *m, size_t max);
void cp_memwriter_free(cp_memwriter_t *m);

/* Base64 (RFC 4648, standard alphabet, with padding). */
size_t cp_b64_enc_len(size_t n);
size_t cp_b64_encode(const uint8_t *in, size_t n, char *out); /* writes NUL; returns strlen */
/* Decodes, ignoring whitespace. Returns CP_ERR_FORMAT on invalid input. */
int cp_b64_decode(const char *in, size_t n, uint8_t *out, size_t out_cap, size_t *out_len);

#ifdef __cplusplus
}
#endif
