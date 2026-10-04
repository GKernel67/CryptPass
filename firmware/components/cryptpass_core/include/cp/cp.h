/*
 * CryptPass core — common definitions.
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CP_FW_VERSION_STR "0.9.0"
#define CP_FW_VERSION_NUM 0x000900u

/* Error codes. All core functions return CP_OK (0) or a negative cp_err_t. */
typedef enum {
    CP_OK = 0,
    CP_ERR_NOMEM = -1,
    CP_ERR_IO = -2,
    CP_ERR_FORMAT = -3,          /* malformed input */
    CP_ERR_AUTH = -4,            /* wrong key / authentication failure */
    CP_ERR_UNSUPPORTED = -5,     /* valid but unsupported feature */
    CP_ERR_LIMIT = -6,           /* size/count limit exceeded */
    CP_ERR_CRYPTO = -7,          /* crypto library failure */
    CP_ERR_STATE = -8,           /* call not valid in current state */
    CP_ERR_NOT_FOUND = -9,
    CP_ERR_INTEGRITY = -10,      /* corrupted data (hash/MAC mismatch after auth ok) */
    CP_ERR_LOCKED_OUT = -11,     /* brute-force delay active */
    CP_ERR_NOT_PROVISIONED = -12,/* device key not provisioned */
    CP_ERR_ARG = -13,
    CP_ERR_DENIED = -14,         /* user denied / policy denied */
    CP_ERR_BUSY = -15,
    CP_ERR_KDF_TOO_LARGE = -16,  /* KDF memory exceeds device capability */
    CP_ERR_ABORTED = -17,
    CP_ERR_WEAK = -18,           /* password rejected by policy */
    CP_ERR_KDBX3 = -19,          /* KDBX 3.x file: must be converted to KDBX 4 */
} cp_err_t;

const char *cp_err_str(int err);

#define CP_ARRAY_LEN(a) (sizeof(a) / sizeof((a)[0]))
#define CP_MIN(a, b) ((a) < (b) ? (a) : (b))
#define CP_MAX(a, b) ((a) > (b) ? (a) : (b))

/* Propagate errors. */
#define CP_TRY(expr)                 \
    do {                             \
        int _cp_rc = (expr);         \
        if (_cp_rc < 0) return _cp_rc; \
    } while (0)

/* Hard limits (ARCHITECTURE.md §7). Platforms with more RAM may raise the
 * memory limits at build time (the Raspberry Pi build does, see rpi/). */
#define CP_MAX_ENTRIES 4000u
#define CP_MAX_GROUPS 500u
#define CP_MAX_FIELD_LEN (64u * 1024u)
#define CP_MAX_CUSTOM_FIELDS 32u
#ifndef CP_MAX_ARENA_BYTES
#define CP_MAX_ARENA_BYTES (1536u * 1024u)
#endif
#define CP_MAX_GROUP_DEPTH 8u
#define CP_MAX_MASTER_PW 128u
#ifndef CP_MAX_KDF_MEMORY
#define CP_MAX_KDF_MEMORY (6u * 1024u * 1024u)
#endif
/* Argon2 memory for newly created vaults / password changes. */
#ifndef CP_KDF_DEFAULT_MEMORY
#define CP_KDF_DEFAULT_MEMORY (4u * 1024u * 1024u)
#endif

/* Little-endian helpers. */
static inline uint16_t cp_rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static inline uint32_t cp_rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static inline uint64_t cp_rd64(const uint8_t *p) { return (uint64_t)cp_rd32(p) | ((uint64_t)cp_rd32(p + 4) << 32); }
static inline void cp_wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static inline void cp_wr32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static inline void cp_wr64(uint8_t *p, uint64_t v) { cp_wr32(p, (uint32_t)v); cp_wr32(p + 4, (uint32_t)(v >> 32)); }

#ifdef __cplusplus
}
#endif
