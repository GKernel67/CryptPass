/*
 * SPDX-License-Identifier: Apache-2.0
 */
#include "cp/lockpolicy.h"

#include "cp/platform.h"

#define KV_FAILS "fail_cnt"

const cp_lock_schedule_t CP_LOCK_SCHEDULE_DEFAULT = {
    .threshold = {5, 10, 15, 20},
    .delay_s = {30, 5 * 60, 30 * 60, 60 * 60},
};

static cp_lock_schedule_t s_sched;
static uint32_t s_fails;
static uint32_t s_allowed_at_ms; /* monotonic ms */
static bool s_waiting;

uint32_t cp_lockpolicy_delay_for(uint32_t failures)
{
    uint32_t d = 0;
    for (int i = 0; i < 4; i++)
        if (failures >= s_sched.threshold[i]) d = s_sched.delay_s[i];
    return d;
}

static void arm(void)
{
    uint32_t d = cp_lockpolicy_delay_for(s_fails);
    s_waiting = d > 0;
    s_allowed_at_ms = cp_plat_millis() + d * 1000u;
}

void cp_lockpolicy_init(const cp_lock_schedule_t *sched)
{
    s_sched = sched ? *sched : CP_LOCK_SCHEDULE_DEFAULT;
    uint32_t v = 0;
    if (cp_kv_get_u32(KV_FAILS, &v) != CP_OK) v = 0;
    s_fails = v;
    arm(); /* full delay after every boot while failures are pending */
}

uint32_t cp_lockpolicy_failures(void)
{
    return s_fails;
}

uint32_t cp_lockpolicy_wait_s(void)
{
    if (!s_waiting) return 0;
    int32_t left = (int32_t)(s_allowed_at_ms - cp_plat_millis());
    if (left <= 0) {
        s_waiting = false;
        return 0;
    }
    return ((uint32_t)left + 999u) / 1000u;
}

int cp_lockpolicy_begin_attempt(void)
{
    if (cp_lockpolicy_wait_s() > 0) return CP_ERR_LOCKED_OUT;
    uint32_t next = s_fails + 1;
    int rc = cp_kv_set_u32(KV_FAILS, next);
    if (rc) return rc;
    s_fails = next;
    return CP_OK;
}

void cp_lockpolicy_success(void)
{
    s_fails = 0;
    s_waiting = false;
    (void)cp_kv_set_u32(KV_FAILS, 0);
}

void cp_lockpolicy_failure(void)
{
    arm();
}
