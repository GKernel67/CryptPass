/*
 * Battery and thermal policy (POWER_DESIGN.md §5, THERMAL_DESIGN.md §5).
 * Pure function of the measurements + previous state, with hysteresis.
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include "cp/platform.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bool warned_low;       /* 15 % */
    bool warned_critical;  /* 5 % */
    bool hot_backlight;    /* battery >= 50 C */
    bool charge_inhibit;   /* battery >= 55 C while charging */
} cp_policy_state_t;

typedef struct {
    uint8_t backlight_cap;  /* max backlight % */
    bool charge_enable;
    bool warn_low;          /* show low-battery toast (edge) */
    bool warn_critical;     /* show critical toast (edge) */
    bool warn_hot;
    bool lock_now;
    bool shutdown_now;      /* lock + ship mode */
    bool allow_update;      /* firmware update / import permitted */
} cp_policy_actions_t;

void cp_policy_eval(const cp_power_info_t *pi, cp_policy_state_t *st, cp_policy_actions_t *act);

#ifdef __cplusplus
}
#endif
