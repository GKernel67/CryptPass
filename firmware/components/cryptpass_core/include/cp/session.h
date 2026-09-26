/*
 * Vault session: unlock/lock orchestration, saving, password change,
 * import/export. The session keeps T (KDF output) in a secure buffer while
 * unlocked so saves do not need the master password again.
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include "cp/db.h"
#include "cp/kdbx.h"
#include "cp/kdf.h"
#include "cp/vault_store.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { CP_SES_NO_VAULT = 0, CP_SES_LOCKED, CP_SES_UNLOCKED } cp_ses_state_t;

typedef struct {
    cp_vault_store_t vs;
    cp_db_t db;
    uint8_t *T;               /* secure, 32 bytes, only while unlocked */
    cp_kdf_params_t kdf;
    cp_kdbx_write_opts_t wopts;
    cp_ses_state_t state;
    bool recovered;           /* opened an older slot because the newest was bad */
    /* import staging */
    cp_db_t import_db;
    uint8_t *import_T;
    cp_kdf_params_t import_kdf;
    bool import_ready;
} cp_session_t;

int cp_session_init(cp_session_t *s, cp_bdev_t *vault);
/* Create a new vault (first run / factory reset). target_ms: KDF calibration target. */
int cp_session_create(cp_session_t *s, const char *pw, size_t len, const char *name, cp_kdf_type_t kdf,
                      uint32_t target_ms);
int cp_session_unlock(cp_session_t *s, const char *pw, size_t len);
int cp_session_unlock_pin(cp_session_t *s, const char *pin, size_t len);
void cp_session_lock(cp_session_t *s);
int cp_session_save(cp_session_t *s);
int cp_session_change_password(cp_session_t *s, const char *pw, size_t len, uint32_t target_ms);
int cp_session_set_pin(cp_session_t *s, const char *pin, size_t len);
int cp_session_export(cp_session_t *s, cp_writer_t *out);
/* Import: parse a KDBX file (from src) into a staging model using its own password. */
int cp_session_import_prepare(cp_session_t *s, cp_reader_t *src, const char *pw, size_t len);
int cp_session_import_commit(cp_session_t *s);
void cp_session_import_cancel(cp_session_t *s);
int cp_session_restore_previous(cp_session_t *s);
int cp_session_factory_reset(cp_session_t *s);
cp_binding_t cp_session_binding(void);

#ifdef __cplusplus
}
#endif
