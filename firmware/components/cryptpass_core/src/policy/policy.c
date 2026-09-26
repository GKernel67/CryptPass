/*
 * SPDX-License-Identifier: Apache-2.0
 */
#include "cp/policy.h"

#include <string.h>

#define T_UNKNOWN INT16_MIN

void cp_policy_eval(const cp_power_info_t *pi, cp_policy_state_t *st, cp_policy_actions_t *a)
{
    memset(a, 0, sizeof(*a));
    a->backlight_cap = 100;
    a->charge_enable = true;
    a->allow_update = true;
    if (!pi->valid) return;

    bool charging = pi->usb_present;
    /* ---- battery level ---- */
    if (!charging && pi->soc_pct <= 15 && !st->warned_low) {
        st->warned_low = true;
        a->warn_low = true;
    }
    if (!charging && pi->soc_pct <= 5 && !st->warned_critical) {
        st->warned_critical = true;
        a->warn_critical = true;
    }
    if (pi->soc_pct >= 20 || charging) st->warned_low = false;
    if (pi->soc_pct >= 8 || charging) st->warned_critical = false;
    if (!charging && (pi->soc_pct <= 3 || (pi->vbat_mv && pi->vbat_mv < 3350))) {
        a->lock_now = true;
        a->shutdown_now = true;
    }
    if (!charging && pi->soc_pct < 30) a->allow_update = false;

    /* ---- battery temperature ---- */
    int16_t bt = pi->batt_temp_c10;
    if (bt != T_UNKNOWN) {
        if (bt >= 500) st->hot_backlight = true;
        else if (bt <= 450) st->hot_backlight = false;
        if (st->hot_backlight) {
            a->backlight_cap = 30;
            a->warn_hot = true;
        }
        if (charging && bt >= 550) st->charge_inhibit = true;
        else if (bt <= 450) st->charge_inhibit = false;
        if (st->charge_inhibit) a->charge_enable = false;
        if (!charging && (bt >= 650 || bt <= -200)) {
            a->lock_now = true;
            a->shutdown_now = true;
        }
    }
    /* ---- die temperature ---- */
    if (pi->die_temp_c10 != T_UNKNOWN && pi->die_temp_c10 >= 850) {
        a->lock_now = true;
        a->shutdown_now = true;
    }
}
