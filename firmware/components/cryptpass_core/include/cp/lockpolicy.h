/*
 * Brute-force protection (THREAT_MODEL.md §4.3).
 *
 * The failure counter is persisted BEFORE every attempt (pre-increment) and
 * reset only after a successful unlock, so cutting power during the KDF
 * cannot erase an attempt. The enforced delay is derived from the counter;
 * after a reboot the delay restarts in full.
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include "cp/cp.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t threshold[4]; /* failures at which delay[i] starts */
    uint32_t delay_s[4];
} cp_lock_schedule_t;

extern const cp_lock_schedule_t CP_LOCK_SCHEDULE_DEFAULT;

void cp_lockpolicy_init(const cp_lock_schedule_t *sched); /* reads counter; arms delay if needed */
uint32_t cp_lockpolicy_failures(void);
/* Seconds until the next attempt is allowed (0 = now). */
uint32_t cp_lockpolicy_wait_s(void);
uint32_t cp_lockpolicy_delay_for(uint32_t failures);
/* Call before running the KDF. Returns CP_ERR_LOCKED_OUT if waiting, or an
 * I/O error if the counter cannot be persisted (attempt must not proceed). */
int cp_lockpolicy_begin_attempt(void);
void cp_lockpolicy_success(void);
void cp_lockpolicy_failure(void); /* counter already incremented; arms the delay */

#ifdef __cplusplus
}
#endif
