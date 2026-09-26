/*
 * UI internals shared by the screen implementations.
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include "cp/db.h"
#include "cp/keys.h"
#include "cp/platform.h"
#include "cp/policy.h"
#include "cp/session.h"
#include "cp/ui.h"
#include "gfx.h"

/* ---------------------------------------------------------------- layout */
#define SB_H 24                  /* status bar */
#define HB_H 22                  /* hint bar */
#define CT_Y SB_H                /* content top */
#define CT_H (CP_LCD_H - SB_H - HB_H)
#define ROW_H 30
#define MARGIN 10

/* ---------------------------------------------------------------- screens */
typedef struct screen {
    const char *name;
    void (*enter)(void);
    void (*resume)(void);   /* child screen popped */
    void (*leave)(void);
    bool (*key)(const cp_key_t *k);
    void (*render)(void);
    void (*job_done)(uint32_t id, int rc);
    void (*tick)(uint32_t now);
    void (*result)(int dialog, int value); /* dialog results */
    void (*usb)(const cp_xfer_frame_t *f); /* USB frames (USB screen only) */
    bool secret;            /* shows secrets: lock/hide on dim */
} screen_t;

void ui_push(screen_t *s);
void ui_pop(void);
void ui_replace(screen_t *s);
void ui_reset_to(screen_t *s); /* clear stack */
screen_t *ui_top(void);
void ui_redraw(void);

/* chrome */
void ui_title(const char *t);
void ui_hints(const char *h);
void ui_toast(const char *msg, uint16_t color);
void ui_error(int rc);

/* jobs */
void ui_job(cp_job_fn fn, void *arg, uint32_t id, const char *msg);

/* locking */
void ui_lock(const char *reason);

/* ------------------------------------------------------------------ settings */
typedef struct {
    uint8_t version;
    uint8_t autolock_idx;   /* 0:30s 1:1m 2:5m 3:10m 4:never */
    uint8_t brightness;     /* 10..100 */
    uint8_t keyclick;
    uint8_t reveal_idx;     /* 0:15s 1:30s 2:60s */
    uint8_t cipher;         /* 1 AES, 2 ChaCha20 */
    uint8_t kdf_type;       /* cp_kdf_type_t for new vaults */
    uint8_t reserved;
    uint32_t last_backup;   /* unix time of last export */
} settings_t;

extern const uint32_t AUTOLOCK_S[5];
extern const char *const AUTOLOCK_LABEL[5];
extern const uint32_t REVEAL_S[3];
void settings_save(void);

/* ------------------------------------------------------------------ app state */
typedef struct {
    cp_session_t ses;
    screen_t *stack[10];
    int depth;
    settings_t set;
    uint32_t now;
    uint32_t last_activity;
    bool busy;
    char busy_msg[48];
    uint32_t busy_job, busy_start;
    bool pending_lock;
    char toast[96];
    uint16_t toast_color;
    uint32_t toast_until;
    char *clip; /* secure 512 */
    size_t clip_len;
    uint32_t clip_until;
    cp_power_info_t pwr;
    cp_policy_state_t pol;
    cp_policy_actions_t act;
    bool usb_mode;
    bool dimmed;
    bool display_off;
    bool redraw;
    uint32_t kdf_target_ms;
    const char *title;
    const char *hints;
    int entry;       /* current entry index (detail/edit) */
    int group;       /* current group for new entries */
} app_t;

extern app_t G;

/* clipboard (device-internal) */
void clip_set(const char *label, const char *s, size_t n);
void clip_clear(void);

/* ------------------------------------------------------------------ widgets */
typedef struct {
    int count, sel, top, rows;
} lst_t;
bool lst_key(lst_t *l, const cp_key_t *k);
void lst_fix(lst_t *l);
typedef void (*row_fn)(int i, int x, int y, int w, int h, bool sel);
void lst_draw(lst_t *l, int x, int y, int w, int h, int row_h, row_fn row);

typedef struct {
    char *buf; /* secure */
    uint16_t cap, len, cur;
    bool masked, reveal, multiline;
} tf_t;
bool tf_init(tf_t *t, uint16_t cap, bool masked);
void tf_free(tf_t *t);
void tf_set(tf_t *t, const char *s, size_t n);
void tf_clear(tf_t *t);
void tf_insert(tf_t *t, uint32_t cp);
bool tf_key(tf_t *t, const cp_key_t *k);
void tf_draw(const tf_t *t, int x, int y, int w, int h, bool focused, const cp_font_t *f);

/* Draw a secret string (e.g. password) grouped in 4s with class colours. */
void draw_password_grouped(const char *pw, size_t n, int x, int y, int w, const cp_font_t *f);
void draw_strength(int x, int y, int w, const char *pw, size_t n);
void draw_panel(int x, int y, int w, int h);

/* dialogs (results via screen->result(dialog_id, value)) */
void dlg_confirm(int id, const char *title, const char *msg, bool danger);
void dlg_message(const char *title, const char *msg);
/* Text prompt; value = 1 on OK, 0 on cancel; text via dlg_prompt_text(). */
void dlg_prompt(int id, const char *title, const char *label, bool masked, uint16_t max, const char *initial);
const char *dlg_prompt_text(size_t *len);
void dlg_prompt_wipe(void);
/* Choice list; value = index or -1. */
void dlg_choose(int id, const char *title, const char *const *items, int n, int sel);
/* Symbol picker; value = code point or 0. */
void dlg_symbols(int id);
/* Group picker; value = group index or -1. */
void dlg_group(int id, int current);

/* screens */
extern screen_t SCR_BOOT, SCR_SETUP, SCR_LOCK, SCR_MAIN, SCR_LIST, SCR_ENTRY, SCR_FIELD, SCR_EDIT, SCR_GEN,
    SCR_SETTINGS, SCR_DB, SCR_INFO, SCR_BATTERY, SCR_USB, SCR_POWER, SCR_NOTES_EDIT;

/* list screen modes */
void list_open(cp_query_kind_t kind, int group, const char *initial_search);
/* generator in pick mode fills the edit screen's password */
void gen_open(bool pick);
bool gen_take(char *out, size_t cap); /* returns picked password */
void gen_discard(void);               /* wipe any picked-but-unused password */
void edit_open(int entry_idx /* -1 = new */, int group);
void field_open(int field /* see entry screen */);
void usb_open(void);
void setup_open_restore(void);

/* job ids */
enum {
    JOB_CREATE = 1, JOB_UNLOCK, JOB_UNLOCK_PIN, JOB_SAVE, JOB_CHPW, JOB_SETPIN, JOB_EXPORT, JOB_IMPORT_PREP,
    JOB_IMPORT_COMMIT, JOB_VERIFY, JOB_RESTORE, JOB_RESET, JOB_FW, JOB_VERIFY_PW
};

/* Save the vault (job). The caller's job_done receives JOB_SAVE. */
void ui_save(void);
