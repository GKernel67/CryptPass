/*
 * KDBX internals shared by reader and writer.
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include "cp/kdbx.h"

/* Outer header field IDs (KDBX 4). */
enum {
    HF_END = 0,
    HF_COMMENT = 1,
    HF_CIPHER_ID = 2,
    HF_COMPRESSION = 3,
    HF_MASTER_SEED = 4,
    HF_TRANSFORM_SEED = 5, /* KDBX 3 */
    HF_TRANSFORM_ROUNDS = 6,
    HF_ENCRYPTION_IV = 7,
    HF_PROTECTED_KEY = 8, /* KDBX 3 */
    HF_STREAM_START = 9,  /* KDBX 3 */
    HF_INNER_RANDOM_ID = 10,
    HF_KDF_PARAMS = 11,
    HF_PUBLIC_CUSTOM = 12,
};

/* Inner header field IDs. */
enum { IH_END = 0, IH_STREAM_ID = 1, IH_STREAM_KEY = 2, IH_BINARY = 3 };

#define INNER_STREAM_CHACHA20 3u

extern const uint8_t CP_UUID_AES256[16];
extern const uint8_t CP_UUID_CHACHA20[16];
extern const uint8_t CP_UUID_TWOFISH[16];
extern const uint8_t CP_UUID_KDF_AES[16];
extern const uint8_t CP_UUID_KDF_ARGON2D[16];
extern const uint8_t CP_UUID_KDF_ARGON2ID[16];

/* VariantDictionary */
int cp_vardict_parse_kdf(const uint8_t *p, size_t n, cp_kdf_params_t *out);
/* Serialise KDF params; returns length or error. buf must be >= 256 bytes. */
int cp_vardict_write_kdf(const cp_kdf_params_t *k, uint8_t *buf, size_t cap);

/* Key schedule */
int cp_kdbx_keys(const uint8_t master_seed[32], const uint8_t T[32], uint8_t cipher_key[32], uint8_t hmac_base[64]);
int cp_kdbx_block_key(uint64_t index, const uint8_t hmac_base[64], uint8_t out[64]);

/* Times */
int64_t cp_kdbx_parse_time(const char *s, size_t n, bool *ok);
void cp_kdbx_format_time(int64_t unix_s, char out[16]);
