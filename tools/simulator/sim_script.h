/*
 * Tiny script language to drive the real UI in the simulator (tests, docs).
 *
 *   type <text>            type characters (spaces kept)
 *   key <NAME> [count]     OK ESC UP DOWN LEFT RIGHT ENTER MENU LOCK DEL CLEAR SYM
 *                          PGUP PGDN HOME END POWER POWER_HOLD
 *   wait <ms>              advance virtual time (ticks every 250 ms)
 *   shot <file.png>        save the frame buffer
 *   expect <screen>        fail if the current screen differs
 *   expect_toast <text>    fail if the toast does not contain text
 *   power soc=<n> usb=<0|1> temp=<c> vbat=<mv>
 *   # comment
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include <stdbool.h>

#include "cp/ui.h"

void sim_ui_start(void);               /* cp_ui_init + event pump */
void sim_ui_event(const cp_event_t *e); /* deliver + drain job completions */
void sim_ui_key(int code, uint32_t ch);
void sim_ui_type(const char *utf8);
void sim_ui_wait(uint32_t ms);
/* Execute one script line; returns false on failure (message in err). */
bool sim_script_line(const char *line, const char *shot_dir, char *err, size_t errlen);
