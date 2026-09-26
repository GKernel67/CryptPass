/*
 * SPDX-License-Identifier: Apache-2.0
 */
#include "sim_script.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sim.h"

#define QMAX 16
static cp_event_t q[QMAX];
static int qn;

static void job_hook(uint32_t id, int rc)
{
    if (qn < QMAX) {
        memset(&q[qn], 0, sizeof(q[qn]));
        q[qn].type = CP_EV_JOB_DONE;
        q[qn].job_id = id;
        q[qn].rc = rc;
        qn++;
    }
}

void sim_ui_event(const cp_event_t *e)
{
    cp_ui_handle_event(e);
    while (qn) {
        cp_event_t ev = q[0];
        memmove(q, q + 1, sizeof(q[0]) * (size_t)(qn - 1));
        qn--;
        cp_ui_handle_event(&ev);
    }
}

void sim_ui_start(void)
{
    sim_use_virtual_time(true);
    sim_set_job_hook(job_hook);
    cp_ui_init();
    cp_event_t e = {.type = CP_EV_POWER};
    sim_ui_event(&e);
}

void sim_ui_key(int code, uint32_t ch)
{
    cp_event_t e = {.type = CP_EV_KEY};
    e.key.code = (uint8_t)code;
    e.key.ch = ch;
    sim_advance_ms(60);
    sim_ui_event(&e);
}

void sim_ui_type(const char *s)
{
    const char *p = s;
    while (*p) {
        const unsigned char *u = (const unsigned char *)p;
        uint32_t cp;
        int n;
        if (u[0] < 0x80) { cp = u[0]; n = 1; }
        else if ((u[0] & 0xE0) == 0xC0) { cp = ((u[0] & 0x1Fu) << 6) | (u[1] & 0x3Fu); n = 2; }
        else if ((u[0] & 0xF0) == 0xE0) { cp = ((u[0] & 0x0Fu) << 12) | ((u[1] & 0x3Fu) << 6) | (u[2] & 0x3Fu); n = 3; }
        else { cp = '?'; n = 1; }
        sim_ui_key(K_CHAR, cp);
        p += n;
    }
}

void sim_ui_wait(uint32_t ms)
{
    while (ms) {
        uint32_t step = ms < 250 ? ms : 250;
        sim_advance_ms(step);
        cp_event_t e = {.type = CP_EV_TICK};
        sim_ui_event(&e);
        ms -= step;
    }
}

static const struct {
    const char *name;
    int code;
} KEYS[] = {
    {"OK", K_OK},       {"ESC", K_ESC},   {"UP", K_UP},       {"DOWN", K_DOWN},   {"LEFT", K_LEFT},
    {"RIGHT", K_RIGHT}, {"ENTER", K_ENTER}, {"MENU", K_MENU}, {"LOCK", K_LOCK},   {"DEL", K_DEL},
    {"CLEAR", K_CLEAR}, {"SYM", K_SYM},   {"PGUP", K_PGUP},   {"PGDN", K_PGDN},   {"HOME", K_HOME},
    {"END", K_END},     {"POWER", K_POWER}, {"POWER_HOLD", K_POWER_HOLD},
};

bool sim_script_line(const char *line, const char *shot_dir, char *err, size_t errlen)
{
    while (*line == ' ' || *line == '\t') line++;
    if (!*line || *line == '#' || *line == '\n') return true;
    char cmd[32] = {0};
    sscanf(line, "%31s", cmd);
    const char *arg = line + strlen(cmd);
    if (*arg == ' ') arg++;
    char a[256];
    snprintf(a, sizeof(a), "%s", arg);
    size_t al = strlen(a);
    while (al && (a[al - 1] == '\n' || a[al - 1] == '\r')) a[--al] = 0;

    if (!strcmp(cmd, "type")) {
        sim_ui_type(a);
    } else if (!strcmp(cmd, "key")) {
        char name[32] = {0};
        int count = 1;
        sscanf(a, "%31s %d", name, &count);
        for (size_t i = 0; i < sizeof(KEYS) / sizeof(KEYS[0]); i++) {
            if (!strcmp(KEYS[i].name, name)) {
                for (int c = 0; c < count; c++) sim_ui_key(KEYS[i].code, 0);
                return true;
            }
        }
        if (strlen(name) == 1) {
            for (int c = 0; c < count; c++) sim_ui_key(K_CHAR, (uint32_t)(unsigned char)name[0]);
            return true;
        }
        snprintf(err, errlen, "unknown key %s", name);
        return false;
    } else if (!strcmp(cmd, "wait")) {
        sim_ui_wait((uint32_t)atoi(a));
    } else if (!strcmp(cmd, "shot")) {
        char path[512];
        snprintf(path, sizeof(path), "%s/%s", shot_dir ? shot_dir : ".", a);
        if (sim_save_png(path)) {
            snprintf(err, errlen, "cannot write %s", path);
            return false;
        }
    } else if (!strcmp(cmd, "expect")) {
        if (strcmp(cp_ui_screen_name(), a)) {
            snprintf(err, errlen, "expected screen '%s', got '%s' (toast: %s)", a, cp_ui_screen_name(), cp_ui_toast());
            return false;
        }
    } else if (!strcmp(cmd, "expect_toast")) {
        if (!strstr(cp_ui_toast(), a)) {
            snprintf(err, errlen, "expected toast '%s', got '%s'", a, cp_ui_toast());
            return false;
        }
    } else if (!strcmp(cmd, "power")) {
        cp_power_info_t *p = sim_power();
        const char *s;
        if ((s = strstr(a, "soc="))) p->soc_pct = (uint8_t)atoi(s + 4);
        if ((s = strstr(a, "usb="))) {
            p->usb_present = atoi(s + 4) != 0;
            p->chg = p->usb_present ? CP_CHG_FAST : CP_CHG_NONE;
            p->input_limit_ma = p->usb_present ? 1500 : 0;
            p->rate_pct_per_h = p->usb_present ? 30 : -2;
        }
        if ((s = strstr(a, "temp="))) p->batt_temp_c10 = (int16_t)(atoi(s + 5) * 10);
        if ((s = strstr(a, "vbat="))) p->vbat_mv = (uint16_t)atoi(s + 5);
        cp_event_t e = {.type = CP_EV_POWER};
        sim_ui_event(&e);
    } else {
        snprintf(err, errlen, "unknown command '%s'", cmd);
        return false;
    }
    return true;
}
