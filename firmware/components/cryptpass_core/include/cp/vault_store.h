/*
 * Power-fail-safe vault storage: two slots on a raw flash partition, each
 * holding a device-wrapped KDBX 4 file (ARCHITECTURE.md §6).
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include "cp/db.h"
#include "cp/io.h"
#include "cp/kdbx.h"
#include "cp/kdf.h"
#include "cp/platform.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CP_VS_MAGIC "CPVAULT1"
#define CP_VS_VERSION 1
#define CP_VS_HDR_SIZE 4096u /* one erase sector */

typedef enum { CP_BIND_NONE = 0, CP_BIND_HMAC_EFUSE = 1 } cp_binding_t;

typedef struct {
    bool valid;          /* header CRC ok */
    bool payload_ok;     /* payload SHA-256 matches */
    uint64_t generation;
    cp_binding_t binding;
    cp_kdf_params_t kdf;
    uint8_t wrap_salt[32];
    uint8_t iv[12];
    uint8_t kcv[16];     /* key check value = HMAC(W, "CPWRAP-KCV")[:16] */
    uint32_t payload_len;
    uint8_t payload_sha[32];
    uint8_t tag[16];
} cp_slot_info_t;

typedef struct {
    cp_bdev_t *bdev;
    uint32_t slot_size;
    cp_slot_info_t slot[2];
    int active;          /* index of newest valid slot, -1 if none */
    bool recovered;      /* newest slot was bad; an older one is active */
} cp_vault_store_t;

/* Scan both slots. Never fails because of corrupted slots; only on I/O errors. */
int cp_vs_init(cp_vault_store_t *vs, cp_bdev_t *bdev);
bool cp_vs_has_vault(const cp_vault_store_t *vs);
int cp_vs_previous_slot(const cp_vault_store_t *vs); /* older valid slot or -1 */

/* Derive T for a slot from the master password (runs the KDF). */
int cp_vs_derive_t(const cp_vault_store_t *vs, int slot, const char *pw, size_t pw_len, uint8_t T[32]);
/* Fast key check with T (wrong password => CP_ERR_AUTH). */
int cp_vs_check_key(const cp_vault_store_t *vs, int slot, const uint8_t T[32]);
/* Open a slot: verify + decrypt + parse into db (db == NULL: verify only). */
int cp_vs_open(cp_vault_store_t *vs, int slot, const uint8_t T[32], cp_db_t *db);
/* Save db into the inactive slot, verify, commit (§6.3). */
int cp_vs_save(cp_vault_store_t *vs, cp_db_t *db, const cp_kdf_params_t *kdf, const uint8_t T[32],
               const cp_kdbx_write_opts_t *opts, cp_binding_t binding);
/* Stream the plain KDBX (unwrapped, still password-encrypted) of the active slot. */
int cp_vs_export(cp_vault_store_t *vs, const uint8_t T[32], cp_writer_t *out);
/* Make the previous (older) slot the newest by bumping its generation. */
int cp_vs_restore_previous(cp_vault_store_t *vs);
/* Erase both slots. */
int cp_vs_erase_all(cp_vault_store_t *vs);

/* Test hook: stop after a given step of the commit protocol (power-cut simulation). */
extern int cp_vs_test_stop_after_step;

#ifdef __cplusplus
}
#endif
