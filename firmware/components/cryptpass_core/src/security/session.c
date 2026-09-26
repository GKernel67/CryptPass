/*
 * SPDX-License-Identifier: Apache-2.0
 */
#include "cp/session.h"

#include <string.h>

#include "cp/lockpolicy.h"
#include "cp/quickunlock.h"
#include "cp/secmem.h"

cp_binding_t cp_session_binding(void)
{
    uint8_t out[32];
    int rc = cp_plat_device_hmac((const uint8_t *)"probe", 5, out);
    cp_memzero(out, sizeof(out));
    return rc == CP_OK ? CP_BIND_HMAC_EFUSE : CP_BIND_NONE;
}

int cp_session_init(cp_session_t *s, cp_bdev_t *vault)
{
    memset(s, 0, sizeof(*s));
    s->wopts.cipher = CP_CIPHER_AES256_CBC;
    s->wopts.compress = true;
    CP_TRY(cp_vs_init(&s->vs, vault));
    s->state = cp_vs_has_vault(&s->vs) ? CP_SES_LOCKED : CP_SES_NO_VAULT;
    s->recovered = s->vs.recovered;
    return CP_OK;
}

static int take_t(cp_session_t *s, const uint8_t T[32])
{
    if (!s->T) s->T = (uint8_t *)cp_secure_alloc(32);
    if (!s->T) return CP_ERR_NOMEM;
    memcpy(s->T, T, 32);
    return CP_OK;
}

int cp_session_create(cp_session_t *s, const char *pw, size_t len, const char *name, cp_kdf_type_t kdf,
                      uint32_t target_ms)
{
    if (s->state == CP_SES_UNLOCKED) return CP_ERR_STATE;
    if (len == 0 || len > CP_MAX_MASTER_PW) return CP_ERR_ARG;
    uint8_t comp[32], T[32];
    int rc = cp_kdf_default_params(&s->kdf, kdf);
    if (!rc && target_ms) rc = cp_kdf_calibrate(&s->kdf, target_ms);
    if (!rc) rc = cp_kdf_composite_password(pw, len, comp);
    if (!rc) rc = cp_kdf_derive(&s->kdf, comp, T);
    cp_memzero(comp, sizeof(comp));
    if (!rc) rc = cp_db_init(&s->db);
    if (!rc) rc = cp_db_create_default(&s->db, name);
    if (!rc) rc = take_t(s, T);
    cp_memzero(T, sizeof(T));
    if (!rc) rc = cp_vs_save(&s->vs, &s->db, &s->kdf, s->T, &s->wopts, cp_session_binding());
    if (rc) {
        cp_session_lock(s);
        s->state = cp_vs_has_vault(&s->vs) ? CP_SES_LOCKED : CP_SES_NO_VAULT;
        return rc;
    }
    cp_qu_disarm();
    s->state = CP_SES_UNLOCKED;
    return CP_OK;
}

/* Open the active slot; on corruption fall back to the previous slot. */
static int open_best(cp_session_t *s, const uint8_t T_active[32], const char *pw, size_t len)
{
    int slot = s->vs.active;
    int rc = cp_db_init(&s->db);
    if (!rc) rc = cp_vs_open(&s->vs, slot, T_active, &s->db);
    if (rc == CP_OK) {
        s->kdf = s->vs.slot[slot].kdf;
        return take_t(s, T_active);
    }
    cp_db_wipe(&s->db);
    if (rc != CP_ERR_INTEGRITY && rc != CP_ERR_FORMAT) return rc;
    int prev = cp_vs_previous_slot(&s->vs);
    if (prev < 0) return rc;
    uint8_t T2[32];
    int rc2;
    if (cp_kdf_params_equal(&s->vs.slot[prev].kdf, &s->vs.slot[slot].kdf)) {
        memcpy(T2, T_active, 32);
        rc2 = CP_OK;
    } else if (pw) {
        rc2 = cp_vs_derive_t(&s->vs, prev, pw, len, T2);
    } else {
        rc2 = rc;
    }
    if (!rc2) rc2 = cp_db_init(&s->db);
    if (!rc2) rc2 = cp_vs_open(&s->vs, prev, T2, &s->db);
    if (!rc2) {
        s->kdf = s->vs.slot[prev].kdf;
        rc2 = take_t(s, T2);
        s->recovered = true;
        s->vs.active = prev; /* next save goes to the corrupted slot */
    } else {
        cp_db_wipe(&s->db);
    }
    cp_memzero(T2, sizeof(T2));
    return rc2;
}

int cp_session_unlock(cp_session_t *s, const char *pw, size_t len)
{
    if (s->state != CP_SES_LOCKED) return CP_ERR_STATE;
    if (len == 0 || len > CP_MAX_MASTER_PW) return CP_ERR_ARG;
    CP_TRY(cp_lockpolicy_begin_attempt()); /* counter persisted before the KDF */
    uint8_t T[32];
    int rc = cp_vs_derive_t(&s->vs, s->vs.active, pw, len, T);
    if (!rc) {
        rc = cp_vs_check_key(&s->vs, s->vs.active, T);
        if (rc == CP_ERR_AUTH) {
            cp_memzero(T, sizeof(T));
            cp_lockpolicy_failure();
            return rc;
        }
        /* Key check passed: the password is correct, whatever happens next. */
        if (!rc) cp_lockpolicy_success();
    }
    /* Other errors before the key check (e.g. out of memory) leave the
     * pre-incremented counter in place: never reset it without proof. */
    if (!rc) rc = open_best(s, T, pw, len);
    cp_memzero(T, sizeof(T));
    if (rc) return rc;
    s->state = CP_SES_UNLOCKED;
    return CP_OK;
}

int cp_session_unlock_pin(cp_session_t *s, const char *pin, size_t len)
{
    if (s->state != CP_SES_LOCKED) return CP_ERR_STATE;
    if (!cp_qu_armed()) return CP_ERR_STATE;
    uint8_t T[32];
    int rc = cp_qu_unlock(pin, len, T);
    if (!rc) rc = cp_vs_check_key(&s->vs, s->vs.active, T);
    if (!rc) rc = open_best(s, T, NULL, 0);
    cp_memzero(T, sizeof(T));
    if (rc) return rc;
    s->state = CP_SES_UNLOCKED;
    return CP_OK;
}

void cp_session_lock(cp_session_t *s)
{
    if (s->db.open) cp_db_wipe(&s->db);
    if (s->T) {
        cp_secure_free(s->T);
        s->T = NULL;
    }
    cp_session_import_cancel(s);
    if (s->state == CP_SES_UNLOCKED) s->state = CP_SES_LOCKED;
}

int cp_session_save(cp_session_t *s)
{
    if (s->state != CP_SES_UNLOCKED || !s->T) return CP_ERR_STATE;
    CP_TRY(cp_db_compact(&s->db));
    int rc = cp_vs_save(&s->vs, &s->db, &s->kdf, s->T, &s->wopts, cp_session_binding());
    if (!rc) s->recovered = false;
    return rc;
}

int cp_session_change_password(cp_session_t *s, const char *pw, size_t len, uint32_t target_ms)
{
    if (s->state != CP_SES_UNLOCKED) return CP_ERR_STATE;
    if (len == 0 || len > CP_MAX_MASTER_PW) return CP_ERR_ARG;
    cp_kdf_params_t k;
    uint8_t comp[32], T[32];
    int rc = cp_kdf_default_params(&k, s->kdf.type == CP_KDF_AES ? CP_KDF_ARGON2D : s->kdf.type);
    if (!rc && target_ms) rc = cp_kdf_calibrate(&k, target_ms);
    if (!rc) rc = cp_kdf_composite_password(pw, len, comp);
    if (!rc) rc = cp_kdf_derive(&k, comp, T);
    cp_memzero(comp, sizeof(comp));
    if (!rc) {
        s->db.key_changed = cp_plat_unix_time();
        rc = cp_vs_save(&s->vs, &s->db, &k, T, &s->wopts, cp_session_binding());
    }
    if (!rc) {
        s->kdf = k;
        memcpy(s->T, T, 32);
        cp_qu_disarm(); /* old PIN blob wraps the old T */
    }
    cp_memzero(T, sizeof(T));
    return rc;
}

int cp_session_set_pin(cp_session_t *s, const char *pin, size_t len)
{
    if (s->state != CP_SES_UNLOCKED || !s->T) return CP_ERR_STATE;
    if (!cp_qu_available()) return CP_ERR_NOT_PROVISIONED;
    return cp_qu_arm(pin, len, s->T, s->vs.slot[s->vs.active].generation);
}

int cp_session_export(cp_session_t *s, cp_writer_t *out)
{
    if (s->state != CP_SES_UNLOCKED || !s->T) return CP_ERR_STATE;
    return cp_vs_export(&s->vs, s->T, out);
}

int cp_session_import_prepare(cp_session_t *s, cp_reader_t *src, const char *pw, size_t len)
{
    /* Allowed on an unlocked vault, or on first run (no vault yet: restore). */
    if (s->state != CP_SES_UNLOCKED && s->state != CP_SES_NO_VAULT) return CP_ERR_STATE;
    cp_session_import_cancel(s);
    cp_kdbx_header_t h;
    uint8_t comp[32], T[32];
    int rc = cp_kdbx_read_header(src, &h);
    if (rc) return rc;
    if (h.kdf.type != CP_KDF_AES && h.kdf.memory > CP_MAX_KDF_MEMORY) rc = CP_ERR_KDF_TOO_LARGE;
    if (!rc) rc = cp_kdf_composite_password(pw, len, comp);
    if (!rc) rc = cp_kdf_derive(&h.kdf, comp, T);
    cp_memzero(comp, sizeof(comp));
    if (!rc) rc = cp_db_init(&s->import_db);
    if (!rc) rc = cp_kdbx_read_body(src, &h, T, &s->import_db);
    if (!rc) {
        s->import_T = (uint8_t *)cp_secure_alloc(32);
        if (!s->import_T) rc = CP_ERR_NOMEM;
        else memcpy(s->import_T, T, 32);
    }
    if (!rc) {
        s->import_kdf = h.kdf;
        s->import_ready = true;
    } else if (s->import_db.open) {
        cp_db_wipe(&s->import_db);
    }
    cp_memzero(T, sizeof(T));
    cp_kdbx_header_free(&h);
    return rc;
}

int cp_session_import_commit(cp_session_t *s)
{
    if (!s->import_ready || (s->state != CP_SES_UNLOCKED && s->state != CP_SES_NO_VAULT)) return CP_ERR_STATE;
    /* Save first; switch the in-RAM model only after a successful commit. */
    int rc = cp_vs_save(&s->vs, &s->import_db, &s->import_kdf, s->import_T, &s->wopts, cp_session_binding());
    if (rc) return rc;
    if (s->db.open) cp_db_wipe(&s->db);
    if (!s->T) s->T = (uint8_t *)cp_secure_alloc(32);
    if (!s->T) {
        cp_session_import_cancel(s);
        s->state = CP_SES_LOCKED; /* vault was saved; user can unlock normally */
        return CP_ERR_NOMEM;
    }
    s->db = s->import_db;
    memset(&s->import_db, 0, sizeof(s->import_db));
    memcpy(s->T, s->import_T, 32);
    s->kdf = s->import_kdf;
    cp_secure_free(s->import_T);
    s->import_T = NULL;
    s->import_ready = false;
    s->state = CP_SES_UNLOCKED;
    cp_qu_disarm();
    return CP_OK;
}

void cp_session_import_cancel(cp_session_t *s)
{
    if (s->import_db.open) cp_db_wipe(&s->import_db);
    if (s->import_T) cp_secure_free(s->import_T);
    s->import_T = NULL;
    s->import_ready = false;
    cp_memzero(&s->import_kdf, sizeof(s->import_kdf));
}

int cp_session_restore_previous(cp_session_t *s)
{
    if (s->state != CP_SES_UNLOCKED) return CP_ERR_STATE;
    CP_TRY(cp_vs_restore_previous(&s->vs));
    /* Reload from the restored slot; it may use different KDF params. */
    cp_session_lock(s);
    s->state = CP_SES_LOCKED;
    return CP_OK;
}

int cp_session_factory_reset(cp_session_t *s)
{
    cp_session_lock(s);
    cp_qu_disarm();
    CP_TRY(cp_vs_erase_all(&s->vs));
    cp_lockpolicy_success();
    s->state = CP_SES_NO_VAULT;
    return CP_OK;
}
