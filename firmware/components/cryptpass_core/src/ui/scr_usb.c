/*
 * USB transfer mode: device side of the transfer protocol (SECURITY.md §7).
 *
 * The host can only *request*; every export/import/firmware operation needs an
 * explicit on-device confirmation, and the device must be unlocked (except a
 * first-run restore when no vault exists yet).
 * SPDX-License-Identifier: Apache-2.0
 */
#include <stdio.h>
#include <string.h>

#include "cp/crypto.h"
#include "cp/io.h"
#include "cp/secmem.h"
#include "ui_int.h"

enum { U_IDLE, U_CONFIRM, U_EXPORTING, U_IMPORT_RECV, U_IMPORT_STAGED, U_IMPORT_READY, U_FW_RECV, U_FW_READY };
static const char *const U_STATE[] = {"Waiting for computer…", "Waiting for your confirmation", "Exporting backup…",
                                      "Receiving backup…",      "Backup received",               "Backup decrypted",
                                      "Receiving firmware…",    "Firmware verified"};

static int u_state;
static uint8_t u_pending_type, u_seq;
static uint32_t u_size, u_got;
static uint8_t u_sha_expect[32];
static char u_version[40];
static cp_sha256_ctx u_sha;
static bool u_sha_active;
static char u_log[6][64];
static int u_nlog;

/* staging writer (16-byte aligned pages, erase on demand) */
static uint8_t *u_page;
static size_t u_page_len;
static uint32_t u_wr_off, u_erased;
static tf_t u_pw;

static void log_line(const char *msg)
{
    if (u_nlog == 6) {
        memmove(u_log[0], u_log[1], sizeof(u_log[0]) * 5);
        u_nlog = 5;
    }
    snprintf(u_log[u_nlog++], sizeof(u_log[0]), "%s", msg);
    ui_redraw();
}

static void send(uint8_t type, const void *payload, uint16_t len)
{
    uint8_t buf[CP_XFER_MAX_PAYLOAD + CP_XFER_OVERHEAD];
    int n = cp_xfer_encode(type, u_seq, (const uint8_t *)payload, len, buf, sizeof(buf));
    if (n > 0) cp_plat_usb_write(buf, (size_t)n);
}

static void send_err(int rc, const char *msg)
{
    uint8_t b[128];
    cp_wr32(b, (uint32_t)rc);
    size_t n = strlen(msg);
    if (n > sizeof(b) - 4) n = sizeof(b) - 4;
    memcpy(b + 4, msg, n);
    send(CP_X_ERROR, b, (uint16_t)(4 + n));
}

static void sha_reset(void)
{
    if (u_sha_active) cp_sha256_free(&u_sha);
    u_sha_active = cp_sha256_start(&u_sha) == CP_OK;
}

static void staging_reset(void)
{
    if (!u_page) u_page = (uint8_t *)cp_plat_alloc_large(4096 + 16);
    u_page_len = 0;
    u_wr_off = 0;
    u_erased = 0;
}

static int staging_flush(bool final)
{
    cp_bdev_t *b = cp_plat_staging_bdev();
    if (!u_page_len) return CP_OK;
    size_t n = u_page_len;
    if (final) {
        size_t pad = (16 - n % 16) % 16;
        memset(u_page + n, 0xFF, pad);
        n += pad;
    }
    while (u_wr_off + n > u_erased) {
        uint32_t chunk = 64u * 1024u;
        if (u_erased + chunk > b->size) chunk = b->size - u_erased;
        if (!chunk) return CP_ERR_LIMIT;
        CP_TRY(b->erase(b->ctx, u_erased, chunk));
        u_erased += chunk;
    }
    CP_TRY(b->write(b->ctx, u_wr_off, u_page, n));
    u_wr_off += (uint32_t)u_page_len;
    u_page_len = 0;
    return CP_OK;
}

static int staging_put(const uint8_t *p, size_t n)
{
    while (n) {
        size_t take = CP_MIN(n, 4096 - u_page_len);
        memcpy(u_page + u_page_len, p, take);
        u_page_len += take;
        p += take;
        n -= take;
        if (u_page_len == 4096) CP_TRY(staging_flush(false));
    }
    return CP_OK;
}

static void staging_wipe(void)
{
    /* The staged file is still KDBX-encrypted; erase it anyway once used. */
    cp_bdev_t *b = cp_plat_staging_bdev();
    if (u_erased) b->erase(b->ctx, 0, u_erased);
    u_erased = 0;
    if (u_page) cp_memzero(u_page, 4096 + 16);
}

typedef struct {
    uint32_t off, len;
} srd_ctx_t;
static srd_ctx_t u_srd;

static int staging_read(void *ctx, uint8_t *buf, size_t n, size_t *got)
{
    srd_ctx_t *c = (srd_ctx_t *)ctx;
    cp_bdev_t *b = cp_plat_staging_bdev();
    size_t take = CP_MIN(n, (size_t)(c->len - c->off));
    *got = 0;
    if (!take) return CP_OK;
    CP_TRY(b->read(b->ctx, c->off, buf, take));
    c->off += (uint32_t)take;
    *got = take;
    return CP_OK;
}

/* --------------------------------------------------------------- jobs */

static uint8_t u_exp_sha[32];

static int exp_write(void *ctx, const uint8_t *buf, size_t n)
{
    (void)ctx;
    CP_TRY(cp_sha256_update(&u_sha, buf, n));
    while (n) {
        uint16_t take = (uint16_t)CP_MIN(n, (size_t)CP_XFER_MAX_PAYLOAD);
        send(CP_X_EXPORT_CHUNK, buf, take);
        buf += take;
        n -= take;
    }
    return CP_OK;
}

static int job_export(void *arg)
{
    (void)arg;
    sha_reset();
    cp_writer_t w = {exp_write, NULL};
    int rc = cp_session_export(&G.ses, &w);
    if (!rc) rc = cp_sha256_finish(&u_sha, u_exp_sha);
    u_sha_active = false;
    return rc;
}

static int job_import_prep(void *arg)
{
    (void)arg;
    u_srd.off = 0;
    u_srd.len = u_size;
    cp_reader_t r = {staging_read, &u_srd};
    return cp_session_import_prepare(&G.ses, &r, u_pw.buf, u_pw.len);
}

static int job_import_commit(void *arg)
{
    (void)arg;
    return cp_session_import_commit(&G.ses);
}

/* ------------------------------------------------------------ protocol */

static bool allowed(void)
{
    return G.ses.state == CP_SES_UNLOCKED;
}

static void reset_state(void)
{
    if (u_state == U_FW_RECV || u_state == U_FW_READY) cp_plat_ota_abort();
    if (u_state >= U_IMPORT_RECV && u_state <= U_IMPORT_READY) {
        cp_session_import_cancel(&G.ses);
        staging_wipe();
    }
    u_state = U_IDLE;
    tf_free(&u_pw);
}

static void on_frame(const cp_xfer_frame_t *f)
{
    u_seq = f->seq;
    const uint8_t *p = f->payload;
    if (G.busy && f->type != CP_X_HELLO) {
        /* A worker job owns the session right now: never touch it from here. */
        send_err(CP_ERR_BUSY, "busy");
        return;
    }
    switch (f->type) {
    case CP_X_HELLO: {
        if (f->len >= 8) {
            int64_t t = (int64_t)cp_rd64(p);
            if (t > 1600000000LL && t < 4102444800LL) cp_plat_set_unix_time(t);
        }
        char info[160];
        int n = snprintf(info, sizeof(info), "CryptPass %s;state=%s;proto=1;max_payload=%u", CP_FW_VERSION_STR,
                         G.ses.state == CP_SES_UNLOCKED ? "unlocked" : G.ses.state == CP_SES_NO_VAULT ? "empty" : "locked",
                         (unsigned)CP_XFER_MAX_PAYLOAD);
        send(CP_X_HELLO_RSP, info, (uint16_t)n);
        log_line("Computer connected");
        return;
    }
    case CP_X_ABORT:
        reset_state();
        send(CP_X_OK, NULL, 0);
        log_line("Aborted by computer");
        return;
    case CP_X_EXPORT_BEGIN:
        if (u_state != U_IDLE || !allowed()) {
            send(CP_X_DENIED, NULL, 0);
            return;
        }
        u_state = U_CONFIRM;
        u_pending_type = f->type;
        send(CP_X_WAIT, NULL, 0);
        dlg_confirm(1, "Export backup?",
                    "Send an encrypted backup (KDBX 4) to the connected computer? It stays protected by your "
                    "master password - keep that password strong.",
                    false);
        return;
    case CP_X_IMPORT_BEGIN:
    case CP_X_FW_BEGIN: {
        bool restore = f->type == CP_X_IMPORT_BEGIN && G.ses.state == CP_SES_NO_VAULT;
        if (u_state != U_IDLE || !(allowed() || restore) || f->len < 36) {
            send(CP_X_DENIED, NULL, 0);
            return;
        }
        if (!G.act.allow_update) {
            send_err(CP_ERR_DENIED, "battery below 30% - connect charger");
            return;
        }
        u_size = cp_rd32(p);
        memcpy(u_sha_expect, p + 4, 32);
        size_t vl = CP_MIN((size_t)f->len - 36, sizeof(u_version) - 1);
        memcpy(u_version, p + 36, vl);
        u_version[vl] = 0;
        for (size_t i = 0; i < vl; i++)
            if ((unsigned char)u_version[i] < 0x20 || (unsigned char)u_version[i] > 0x7e) u_version[i] = '?';
        uint32_t max = f->type == CP_X_IMPORT_BEGIN ? cp_plat_staging_bdev()->size : 3u * 1024u * 1024u;
        if (u_size == 0 || u_size > max) {
            send_err(CP_ERR_LIMIT, "size not acceptable");
            return;
        }
        u_state = U_CONFIRM;
        u_pending_type = f->type;
        send(CP_X_WAIT, NULL, 0);
        char msg[200];
        if (f->type == CP_X_IMPORT_BEGIN) {
            snprintf(msg, sizeof(msg),
                     "Receive a backup file (%lu KB) from the computer? You will need that backup's password. "
                     "Nothing changes until you confirm again.",
                     (unsigned long)(u_size / 1024 + 1));
            dlg_confirm(1, restore ? "Restore backup?" : "Import backup?", msg, false);
        } else {
            snprintf(msg, sizeof(msg),
                     "Install firmware \"%s\" (%lu KB), SHA-256 %02x%02x%02x%02x…? Only images signed by the "
                     "manufacturer will boot on production devices.",
                     u_version, (unsigned long)(u_size / 1024 + 1), u_sha_expect[0], u_sha_expect[1], u_sha_expect[2],
                     u_sha_expect[3]);
            dlg_confirm(1, "Firmware update?", msg, true);
        }
        return;
    }
    case CP_X_IMPORT_CHUNK:
    case CP_X_FW_CHUNK: {
        bool imp = f->type == CP_X_IMPORT_CHUNK;
        if (u_state != (imp ? U_IMPORT_RECV : U_FW_RECV) || u_got + f->len > u_size) {
            send(CP_X_DENIED, NULL, 0);
            return;
        }
        int rc = imp ? staging_put(p, f->len) : cp_plat_ota_write(p, f->len);
        if (!rc) rc = cp_sha256_update(&u_sha, p, f->len);
        if (rc) {
            send_err(rc, "write failed");
            reset_state();
            return;
        }
        u_got += f->len;
        send(CP_X_OK, NULL, 0);
        ui_redraw();
        return;
    }
    case CP_X_IMPORT_END:
    case CP_X_FW_END: {
        bool imp = f->type == CP_X_IMPORT_END;
        if (u_state != (imp ? U_IMPORT_RECV : U_FW_RECV) || u_got != u_size) {
            send(CP_X_DENIED, NULL, 0);
            return;
        }
        uint8_t d[32];
        int rc = imp ? staging_flush(true) : CP_OK;
        if (!rc) rc = cp_sha256_finish(&u_sha, d);
        u_sha_active = false;
        if (!rc && !cp_ct_equal(d, u_sha_expect, 32)) rc = CP_ERR_INTEGRITY;
        if (!rc && !imp) rc = cp_plat_ota_end(); /* signature/image verification */
        if (rc) {
            send_err(rc, imp ? "backup checksum mismatch" : "firmware verification failed");
            log_line(imp ? "Backup rejected (checksum)" : "Firmware rejected");
            reset_state();
            return;
        }
        send(CP_X_OK, NULL, 0);
        if (imp) {
            u_state = U_IMPORT_STAGED;
            log_line("Backup received - enter its password");
            dlg_prompt(2, "Backup password", "Master password of the received backup file", true, CP_MAX_MASTER_PW, NULL);
        } else {
            u_state = U_FW_READY;
            log_line("Firmware verified");
            dlg_confirm(4, "Install firmware?", "The new firmware was verified. Lock, install and restart now?", true);
        }
        return;
    }
    default:
        send(CP_X_DENIED, NULL, 0);
        return;
    }
}

/* ---------------------------------------------------------------- screen */

void usb_open(void)
{
    if (G.ses.state != CP_SES_UNLOCKED && G.ses.state != CP_SES_NO_VAULT) return;
    ui_push(&SCR_USB);
}

static void usb_enter(void)
{
    u_state = U_IDLE;
    u_nlog = 0;
    G.usb_mode = true;
    cp_plat_usb_mode(true);
    log_line("USB transfer mode enabled");
}

static void usb_leave(void)
{
    reset_state();
    G.usb_mode = false;
    cp_plat_usb_mode(false);
    if (u_page) {
        cp_large_free_wipe(u_page, 4096 + 16);
        u_page = NULL;
    }
}

static void usb_render(void)
{
    ui_title("USB transfer mode");
    gfx_icon(ICON_USB, MARGIN, CT_Y + 10, C_ACCENT);
    gfx_text(&CP_FONT_BODY, MARGIN + 24, CT_Y + 8, U_STATE[u_state], C_TEXT);
    gfx_text(&CP_FONT_SMALL, MARGIN, CT_Y + 36, "Run tools/cryptpass_cli.py on your computer.", C_DIM);
    gfx_text(&CP_FONT_SMALL, MARGIN, CT_Y + 54, "Every request must be confirmed here.", C_DIM);
    if (u_state == U_IMPORT_RECV || u_state == U_FW_RECV) {
        int w = CP_LCD_W - 2 * MARGIN;
        gfx_rect(MARGIN, CT_Y + 80, w, 14, C_LINE);
        gfx_fill(MARGIN + 2, CT_Y + 82, (int)((int64_t)(w - 4) * u_got / (u_size ? u_size : 1)), 10, C_ACCENT);
    }
    for (int i = 0; i < u_nlog; i++) gfx_text(&CP_FONT_SMALL, MARGIN, CT_Y + 110 + i * 20, u_log[i], C_TEXT);
    ui_hints("ESC Leave USB mode");
}

static void usb_result(int id, int v)
{
    if (id == 1) { /* confirmation of a *_BEGIN */
        if (v != 1) {
            send(CP_X_DENIED, NULL, 0);
            log_line("Request denied by user");
            u_state = U_IDLE;
            return;
        }
        if (u_pending_type == CP_X_EXPORT_BEGIN) {
            u_state = U_EXPORTING;
            uint8_t sz[4];
            cp_wr32(sz, G.ses.vs.slot[G.ses.vs.active].payload_len);
            send(CP_X_EXPORT_INFO, sz, 4);
            ui_job(job_export, NULL, JOB_EXPORT, "Exporting backup…");
        } else if (u_pending_type == CP_X_IMPORT_BEGIN) {
            staging_reset();
            sha_reset();
            u_got = 0;
            u_state = u_page ? U_IMPORT_RECV : U_IDLE;
            if (u_page) send(CP_X_OK, NULL, 0);
            else send_err(CP_ERR_NOMEM, "no memory");
        } else {
            int rc = cp_plat_ota_begin(u_size);
            if (rc) {
                send_err(rc, "cannot start update");
                u_state = U_IDLE;
                return;
            }
            sha_reset();
            u_got = 0;
            u_state = U_FW_RECV;
            send(CP_X_OK, NULL, 0);
        }
    } else if (id == 2) { /* backup password */
        if (v != 1) {
            reset_state();
            log_line("Import cancelled");
            return;
        }
        size_t n;
        const char *t = dlg_prompt_text(&n);
        tf_free(&u_pw);
        tf_init(&u_pw, CP_MAX_MASTER_PW, true);
        tf_set(&u_pw, t, n);
        dlg_prompt_wipe();
        ui_job(job_import_prep, NULL, JOB_IMPORT_PREP, "Decrypting backup…");
    } else if (id == 3) { /* import summary confirm */
        if (v == 1) ui_job(job_import_commit, NULL, JOB_IMPORT_COMMIT, "Saving imported vault…");
        else {
            reset_state();
            log_line("Import cancelled");
        }
    } else if (id == 4) { /* firmware activate */
        if (v == 1 && cp_plat_ota_activate() == CP_OK) {
            log_line("Restarting into new firmware");
            ui_lock(NULL);
            cp_plat_reboot();
        } else {
            reset_state();
            log_line("Firmware update cancelled");
        }
    }
}

static void usb_job_done(uint32_t id, int rc)
{
    if (id == JOB_EXPORT) {
        if (rc) {
            send_err(rc, "export failed");
            log_line("Export FAILED");
        } else {
            send(CP_X_EXPORT_END, u_exp_sha, 32);
            G.set.last_backup = (uint32_t)cp_plat_unix_time();
            settings_save();
            log_line("Backup exported");
        }
        u_state = U_IDLE;
    } else if (id == JOB_IMPORT_PREP) {
        tf_free(&u_pw);
        if (rc) {
            log_line(rc == CP_ERR_AUTH ? "Wrong backup password" : cp_err_str(rc));
            ui_error(rc);
            if (rc == CP_ERR_AUTH) {
                u_state = U_IMPORT_STAGED;
                dlg_prompt(2, "Backup password", "Wrong password - try again (ESC cancels)", true, CP_MAX_MASTER_PW, NULL);
            } else {
                reset_state();
            }
            return;
        }
        u_state = U_IMPORT_READY;
        const cp_db_t *d = &G.ses.import_db;
        const cp_import_report_t *r = &d->report;
        char msg[256];
        snprintf(msg, sizeof(msg),
                 "Backup: %lu entries, %lu groups.%s%s Not kept: %lu history, %lu attachments, %lu icons, %lu custom "
                 "data. Replace the vault on this device? (The current vault stays as 'previous version'.)",
                 (unsigned long)d->n_entries, (unsigned long)d->n_groups, "", "", (unsigned long)r->history_items,
                 (unsigned long)r->attachments, (unsigned long)r->custom_icons, (unsigned long)r->custom_data);
        dlg_confirm(3, "Replace vault?", msg, true);
    } else if (id == JOB_IMPORT_COMMIT) {
        staging_wipe();
        u_state = U_IDLE;
        if (rc) {
            ui_error(rc);
            log_line("Import FAILED - vault unchanged");
        } else {
            log_line("Backup imported");
            if (G.depth >= 2 && G.stack[G.depth - 2] == &SCR_SETUP) ui_reset_to(&SCR_MAIN); /* first-run restore */
            ui_toast("Backup imported", C_OK);
        }
    }
}

static bool usb_key(const cp_key_t *k)
{
    if (k->code == K_ESC) {
        ui_pop(); /* back to the menu (or to first-run setup) */
        return true;
    }
    return false;
}

screen_t SCR_USB = {.name = "usb",
                    .enter = usb_enter,
                    .leave = usb_leave,
                    .render = usb_render,
                    .key = usb_key,
                    .result = usb_result,
                    .job_done = usb_job_done,
                    .usb = on_frame};
