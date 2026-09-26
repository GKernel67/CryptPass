/*
 * Key derivation functions supported by KDBX 4: Argon2d, Argon2id, AES-KDF.
 * Argon2 comes from the PHC reference implementation; AES from mbedTLS.
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include "cp/cp.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { CP_KDF_NONE = 0, CP_KDF_AES = 1, CP_KDF_ARGON2D = 2, CP_KDF_ARGON2ID = 3 } cp_kdf_type_t;

typedef struct {
    cp_kdf_type_t type;
    uint8_t salt[32];     /* KDBX "S" (Argon2 salt / AES-KDF seed); 32 bytes for AES-KDF */
    uint32_t salt_len;
    uint64_t memory;      /* Argon2 "M" in bytes */
    uint64_t iterations;  /* Argon2 "I" */
    uint32_t parallelism; /* Argon2 "P" */
    uint32_t version;     /* Argon2 "V" (0x10 or 0x13) */
    uint64_t aes_rounds;  /* AES-KDF "R" */
} cp_kdf_params_t;

/* Compute T = KDF(composite_key). Returns CP_ERR_KDF_TOO_LARGE if the memory
 * requirement exceeds CP_MAX_KDF_MEMORY. */
int cp_kdf_derive(const cp_kdf_params_t *p, const uint8_t composite[32], uint8_t out_t[32]);

/* Composite key for a password-only KDBX key: SHA256(SHA256(password)). */
int cp_kdf_composite_password(const char *pw, size_t len, uint8_t out[32]);

/* Default parameters for new vaults (fresh random salt). */
int cp_kdf_default_params(cp_kdf_params_t *p, cp_kdf_type_t type);

/* Pick iterations so one derivation takes ~target_ms on this device. */
int cp_kdf_calibrate(cp_kdf_params_t *p, uint32_t target_ms);

bool cp_kdf_params_equal(const cp_kdf_params_t *a, const cp_kdf_params_t *b);

#ifdef __cplusplus
}
#endif
