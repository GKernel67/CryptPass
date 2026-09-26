/*
 * KDBX 4.x reader/writer (subset — docs/DATABASE.md).
 * Read: KDBX 4.0 and 4.1, AES-256-CBC or ChaCha20 payload, gzip or none,
 *       Argon2d / Argon2id / AES-KDF, ChaCha20 inner stream.
 * Write: KDBX 4.0, AES-256-CBC (default) or ChaCha20, gzip.
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include "cp/crypto.h"
#include "cp/db.h"
#include "cp/io.h"
#include "cp/kdf.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CP_KDBX_SIG1 0x9AA2D903u
#define CP_KDBX_SIG2 0xB54BFB67u
#define CP_KDBX_VERSION_40 0x00040000u
#define CP_KDBX_VERSION_41 0x00040001u
#define CP_KDBX_MAX_HEADER (64u * 1024u)
#define CP_KDBX_MAX_BLOCK (2u * 1024u * 1024u)
#define CP_KDBX_WRITE_BLOCK (64u * 1024u)

typedef struct {
    uint32_t version;
    cp_cipher_id_t cipher;
    uint32_t compression; /* 0 none, 1 gzip */
    uint8_t master_seed[32];
    uint8_t iv[16];
    uint32_t iv_len;
    cp_kdf_params_t kdf;
    uint8_t header_hmac[32]; /* as stored in file */
    uint8_t *raw;            /* raw header bytes (for HMAC) */
    size_t raw_len;
} cp_kdbx_header_t;

/* Parse and hash-check the outer header (does not need the key). */
int cp_kdbx_read_header(cp_reader_t *r, cp_kdbx_header_t *h);
/* Verify header HMAC with T, then stream-verify/decrypt/parse the body.
 * db == NULL: verify-only (all MACs, padding, gzip CRC, XML well-formedness).
 * Returns CP_ERR_AUTH for a wrong key, CP_ERR_INTEGRITY for corruption. */
int cp_kdbx_read_body(cp_reader_t *r, const cp_kdbx_header_t *h, const uint8_t T[32], cp_db_t *db);
void cp_kdbx_header_free(cp_kdbx_header_t *h);

typedef struct {
    cp_cipher_id_t cipher;
    bool compress;
} cp_kdbx_write_opts_t;

int cp_kdbx_write(cp_writer_t *w, cp_db_t *db, const cp_kdf_params_t *kdf, const uint8_t T[32],
                  const cp_kdbx_write_opts_t *opts);

/* KDBX time helpers (seconds since 0001-01-01 vs. Unix). */
#define CP_KDBX_EPOCH_OFFSET 62135596800LL

#ifdef __cplusplus
}
#endif
