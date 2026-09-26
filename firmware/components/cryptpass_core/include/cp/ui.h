/*
 * UI entry points. The platform owns the event queue and calls
 * cp_ui_handle_event() from a single task (the UI task).
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include "cp/keys.h"
#include "cp/session.h"
#include "cp/xfer.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    CP_EV_KEY = 1,
    CP_EV_TICK,       /* periodic, every ~250 ms */
    CP_EV_JOB_DONE,   /* worker finished (job_id, rc) */
    CP_EV_POWER,      /* power/thermal measurements updated */
    CP_EV_USB_FRAME,  /* a complete, CRC-valid USB transfer frame */
} cp_event_type_t;

typedef struct {
    uint8_t type;
    cp_key_t key;
    uint32_t job_id;
    int rc;
    const cp_xfer_frame_t *frame; /* valid only during the call */
} cp_event_t;

void cp_ui_init(void);
void cp_ui_deinit(void); /* wipe + release everything (tests, orderly shutdown) */
void cp_ui_handle_event(const cp_event_t *ev);

/* Introspection (tests, platform) */
const char *cp_ui_screen_name(void);
bool cp_ui_unlocked(void);
bool cp_ui_busy(void);
bool cp_ui_usb_mode(void);
cp_session_t *cp_ui_session(void);
const char *cp_ui_toast(void);
/* KDF calibration target for new vaults / password changes (ms). */
void cp_ui_set_kdf_target(uint32_t ms);

#ifdef __cplusplus
}
#endif
